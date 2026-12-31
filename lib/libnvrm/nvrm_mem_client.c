/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_client.c - the memory core's per-device client: spare descriptors,
 *   open and close, the client's statistics and thread messages.
 */
#include <sys/capsicum.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_mem_priv.h"

/* The class the device reports for an engine: 0 when it reports none. */
static uint32_t
class_of(const nvrm_u64 *f)
{
	return (NVRM_HAVE(*f) ? (uint32_t)f->value : 0);
}

/* The bytes of the low window: what NVRM_VA_WINDOW_* name, in whole
 * NVRM_VA_WINDOW_ALIGN. */
static uint64_t
window_part(uint64_t count, uint64_t each, uint64_t granule)
{
	return (count * ((each + granule - 1) & ~(granule - 1)));
}

/* Every reservation of the window takes whole granules (see window_span in
 * nvrm_mem_va.c), so each part is counted in granules. */
static uint64_t
low_window_bytes(uint64_t granule)
{
	return (window_part(NVRM_VA_WINDOW_CHANNELS,
	    NVRM_CHAN_BYTES(NVRM_CHAN_ENTRIES_DEFAULT), granule) +
	    window_part(NVRM_VA_WINDOW_COMPUTE_QUEUES, NVRM_VA_WINDOW_AREA_BYTES,
	    granule) +
	    window_part(NVRM_VA_WINDOW_SEM_POOLS,
	    (uint64_t)NVRM_SEM_SLOTS_MAX * NVRM_SEM_SLOT_BYTES, granule));
}

/*
 * Keep the window just below 2^40 (or the end of a space that ends lower),
 * taken out of the general allocator.  A space too small to spare it has none:
 * the reservations with a limit are then served by the general allocator as
 * they were.  An allocation that fails refuses the open.
 */
static int
low_window_open(nvrm_client *cl)
{
	uint64_t top = cl->va_end < NVRM_VA_NARROW_END ? cl->va_end :
	    NVRM_VA_NARROW_END;
	uint64_t bytes = low_window_bytes(cl->va_granule);

	if (top < cl->va_base + 2 * bytes)
		return (NVRM_OK);
	cl->low_end = top;
	cl->low_base = top - bytes;
	if (nvrm_va_take(cl->va, cl->low_base, bytes) != NVRM_OK)
		return (NVRM_E_NOMEM);
	cl->low = nvrm_va_new(cl->low_base, cl->low_end);
	if (cl->low == NULL) {
		(void)nvrm_va_free(cl->va, cl->low_base, bytes);
		return (NVRM_E_NOMEM);
	}
	return (NVRM_OK);
}

int (*nvrm_capmode_hook)(void);
void (*nvrm_mem_adopt_hook)(void);

/* Only the process that opened the client may create or act on its objects. */
int
nvrm_mem_owner_check(nvrm_client *cl)
{
	if (nvrm_owner_is_me(&cl->owner))
		return (NVRM_OK);
	return (nvrm_client_fail(cl, NVRM_E_DENIED,
	    "this process did not open the client "
	    "(it is a fork() child): it may only release what it holds and "
	    "close the client"));
}

static int
in_capmode(void)
{
	unsigned mode = 0;

	if (nvrm_capmode_hook != NULL)
		return (nvrm_capmode_hook());
	cap_getmode(&mode);
	return (mode != 0);
}

/* ---- spare descriptors --------------------------------------------------- */

static int
pool_push(nvrm_pool *p, int fd)
{
	int *n;

	if (p->n == p->cap) {
		n = NVRM_CALLOC(p->cap + 8, sizeof(int));
		if (n == NULL)
			return (NVRM_E_NOMEM);
		if (p->n > 0)
			memcpy(n, p->fd, p->n * sizeof(int));
		free(p->fd);
		p->fd = n;
		p->cap += 8;
	}
	p->fd[p->n++] = fd;
	return (NVRM_OK);
}

static int
pool_fill(nvrm_client *cl, int kind, unsigned count)
{
	unsigned i;
	int fd, rc;

	for (i = 0; i < count; i++) {
		rc = cl->mops->desc_open(cl->bc, kind, &fd, cl->errmsg,
		    sizeof(cl->errmsg));
		if (rc != NVRM_OK)
			return (rc);
		rc = pool_push(&cl->pool[kind], fd);
		if (rc != NVRM_OK) {
			close(fd);
			return (nvrm_client_fail(cl, rc, "out of memory"));
		}
	}
	return (NVRM_OK);
}

/*
 * A spare descriptor.  Before capability mode a missing one is simply opened;
 * in capability mode nothing can be opened, so the pre-opened ones are all
 * there is.
 */
int
nvrm_mem_pool_take(nvrm_client *cl, int kind, int *fd)
{
	nvrm_pool *p = &cl->pool[kind];

	if (p->n > 0) {
		*fd = p->fd[--p->n];
		return (NVRM_OK);
	}
	if (in_capmode())
		return (nvrm_client_fail(cl, NVRM_E_NOSLOT,
		    "no spare %s descriptor is "
		    "left and none can be opened in capability mode (raise "
		    "nvrm_open_opts.%s)", kind == NVRM_DESC_EXPORT ? "export" :
		    "mapping", kind == NVRM_DESC_EXPORT ? "export_slots" :
		    "map_slots"));
	return (cl->mops->desc_open(cl->bc, kind, fd, cl->errmsg,
	    sizeof(cl->errmsg)));
}

/*
 * The descriptor a CPU mapping of memory in this place is made on: the RM
 * maps video memory through the GPU's device node and system memory through
 * the control device (nvrm_internal.h, NVRM_DESC_MAP).
 */
int
nvrm_mem_map_desc_kind(int place)
{
	return (place == NVRM_PLACE_SYSMEM ? NVRM_DESC_MAP_CTL : NVRM_DESC_MAP);
}

/* ---- client -------------------------------------------------------------- */

static void
set_err(char *err, size_t errlen, const char *msg)
{
	if (err != NULL && errlen > 0)
		snprintf(err, errlen, "%s", msg);
}

static int
check_open_opts(const nvrm_open_opts *o, nvrm_open_cfg *cfg, char *err,
    size_t errlen)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->export_slots = NVRM_EXPORT_SLOTS_DEFAULT;
	if (o == NULL)
		return (NVRM_OK);
	if (!size_ok(o->size, sizeof(*o))) {
		set_err(err, errlen, "nvrm_open_opts has the wrong size: it "
		    "was built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	if ((o->flags & ~NVRM_OPEN_KNOWN_FLAGS) != 0) {
		set_err(err, errlen, "unknown open flags: the options were "
		    "built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	if (o->map_slots > NVRM_SLOTS_MAX || o->export_slots > NVRM_SLOTS_MAX) {
		if (err != NULL && errlen > 0)
			snprintf(err, errlen, "nvrm_open_opts.%s is %u, above "
			    "the limit of %u spare descriptors (NVRM_SLOTS_MAX)",
			    o->map_slots > NVRM_SLOTS_MAX ? "map_slots" :
			    "export_slots", o->map_slots > NVRM_SLOTS_MAX ?
			    o->map_slots : o->export_slots, NVRM_SLOTS_MAX);
		return (NVRM_E_INVAL);
	}
	cfg->allow_map = (o->flags & NVRM_OPEN_ALLOW_MAP) != 0;
	if (cfg->allow_map)
		cfg->map_slots = o->map_slots != 0 ? o->map_slots :
		    NVRM_MAP_SLOTS_DEFAULT;
	if (o->export_slots != 0)
		cfg->export_slots = o->export_slots;
	return (NVRM_OK);
}

/* A limit of the device as the client keeps it: 0 when the device does not
 * say, and no more than 32 bits (a value beyond them is a bound that no
 * launch can reach, not a small number). */
static uint32_t
limit32(const nvrm_u64 *v)
{
	if (!NVRM_HAVE(*v))
		return (0);
	return (v->value > UINT32_MAX ? UINT32_MAX : (uint32_t)v->value);
}

static void
free_pools(nvrm_client *cl)
{
	unsigned k, i;

	for (k = 0; k < NVRM_DESC__COUNT; k++) {
		for (i = 0; i < cl->pool[k].n; i++)
			close(cl->pool[k].fd[i]);
		free(cl->pool[k].fd);
	}
}

/* The clients that are alive: the calls that make an object on a client
 * (the OS event, the semaphore pool) refuse a client that was closed. */
static nvrm_live_set live_clients = NVRM_LIVE_SET_INIT;

/* The error lock is recursive: the channel calls hold it across the memory
 * calls they make, and those take it again. */
static void
client_locks_init(nvrm_client *cl)
{
	pthread_mutexattr_t attr;

	(void)pthread_mutexattr_init(&attr);
	(void)pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	(void)pthread_mutex_init(&cl->errlock, &attr);
	(void)pthread_rwlock_init(&cl->chanlist, NULL);
	(void)pthread_mutexattr_destroy(&attr);
}

/* A fork child has one thread: a lock another thread of the parent held at
 * the fork would never be released there, and every call on the client takes
 * it.  The parent's handler before the fork holds the set's lock, so that no
 * thread is inside an open or a close of a client at the fork (the list is
 * whole in the child); the child makes the locks of every live client new
 * and releases the set's lock; the parent releases its own.  The locks of a
 * channel, an event, a semaphore pool, a compute queue and a managed session
 * are not renewed: no path of a fork child takes them (it destroys and
 * closes through the client's locks only); a path that does must renew them
 * here. */
void
nvrm_clients_fork_prepare(void)
{
	(void)pthread_mutex_lock(&live_clients.lock);
}

void
nvrm_clients_fork_parent(void)
{
	(void)pthread_mutex_unlock(&live_clients.lock);
}

void
nvrm_clients_fork_child(void)
{
	nvrm_live *it;

	for (it = live_clients.head; it != NULL; it = it->next)
		client_locks_init((nvrm_client *)it);
	(void)pthread_mutex_unlock(&live_clients.lock);
}
_Static_assert(offsetof(nvrm_client, live) == 0,
    "the live link is the first member: the pointer of the client is the link");

int
nvrm_client_is_live(const nvrm_client *cl)
{
	return (nvrm_live_has(&live_clients, cl));
}

static void
client_free(nvrm_client *cl)
{
	(void)pthread_mutex_destroy(&cl->errlock);
	(void)pthread_rwlock_destroy(&cl->chanlist);
	free(cl);
}

int
nvrm_client_open(const nvrm_device *dev, const nvrm_open_opts *opts,
    nvrm_client **clp, char *err, size_t errlen)
{
	const nvrm_device_info *info;
	const nvrm_mem_ops *mops;
	nvrm_open_cfg cfg;
	nvrm_vainfo vi = { 0 };
	nvrm_client *cl;
	int rc;

	*clp = NULL;
	set_err(err, errlen, "");
	rc = check_open_opts(opts, &cfg, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	mops = dev->ctx->ops->mem;
	if (mops == NULL) {
		set_err(err, errlen, "the backend has no memory support");
		return (NVRM_E_NOTSUP);
	}
	cl = NVRM_CALLOC(1, sizeof(*cl));
	if (cl == NULL) {
		set_err(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	nvrm_owner_set(&cl->owner);
	client_locks_init(cl);
	info = &dev->info;
	cl->ops = dev->ctx->ops;
	cl->mops = mops;
	cl->vram_size = info->vram_size;
	cl->wc_cap = info->caps[NVRM_CAPIDX_OS_DEVICE_WC];
	cl->page_sizes = info->page_sizes;
	cl->max_warps_per_mp = limit32(&info->max_warps_per_mp);
	cl->max_blocks_per_mp = limit32(&info->max_blocks_per_mp);
	cl->tpc_count = limit32(&info->tpc_count);
	cl->mp_per_tpc = limit32(&info->mp_per_tpc);
	cl->host = mops->host();
	cl->allow_map = cfg.allow_map;
	rc = mops->client_open(dev->ctx->be, dev->gpu, &cfg, &cl->bc, &vi, err,
	    errlen);
	if (rc != NVRM_OK) {
		client_free(cl);
		return (rc);
	}
	cl->va = vi.base < vi.end ? nvrm_va_new(vi.base, vi.end) : NULL;
	if (cl->va == NULL) {
		rc = vi.base < vi.end ? NVRM_E_NOMEM : NVRM_E_RANGE;
		set_err(err, errlen, rc == NVRM_E_NOMEM ? "out of memory" :
		    "the backend reported an empty VA space");
		mops->client_close(cl->bc);
		client_free(cl);
		return (rc);
	}
	cl->va_base = vi.base;
	cl->va_end = vi.end;
	cl->va_granule = vi.granule;	/* a power of two: the backend says it */
	cl->va_class[NVRM_VA_CLASS_HOST] = class_of(&info->cls_gpfifo);
	cl->va_class[NVRM_VA_CLASS_COMPUTE] = class_of(&info->cls_compute);
	cl->va_class[NVRM_VA_CLASS_COPY] = class_of(&info->cls_copy);
	rc = low_window_open(cl);
	if (rc != NVRM_OK) {
		set_err(err, errlen, "out of memory");
		nvrm_client_close(cl);
		return (rc);
	}
	rc = pool_fill(cl, NVRM_DESC_MAP, cfg.map_slots);
	if (rc == NVRM_OK)
		rc = pool_fill(cl, NVRM_DESC_MAP_CTL, cfg.map_slots);
	if (rc == NVRM_OK)
		rc = pool_fill(cl, NVRM_DESC_EXPORT, cfg.export_slots);
	if (rc != NVRM_OK) {
		set_err(err, errlen, cl->errmsg);
		nvrm_client_close(cl);
		return (rc);
	}
	nvrm_live_add(&live_clients, &cl->live);
	*clp = cl;
	return (NVRM_OK);
}

/* A release the backend refused: counted, and the message kept. */
void
nvrm_mem_count_failed(nvrm_client *cl, int rc)
{
	if (rc != NVRM_OK)
		cl->st.failed_releases++;
}

void
nvrm_client_close(nvrm_client *cl)
{
	nvrm_reserve *r;
	nvrm_gmap *g;
	int rc;

	if (cl == NULL)
		return;
	/* The managed session first: its descriptors and registrations go
	 * before the channels and the RM handles they name. */
	nvrm_managed_client_release(cl);
	/* The channels go with no lock of the client held: a destroy waits for
	 * the walkers that hold a channel, and a walker takes the message lock
	 * in the status call it makes (each destroy takes the lock for itself). */
	while (cl->channels != NULL)
		nvrm_chan_destroy(cl->channels);
	/* The message belongs to the client: the releases below write it. */
	lock_err(cl);
	nvrm_chan_release_held(cl);
	/* The pools hold memory and an event of the client: they go
	 * before the events and the memory are freed. */
	nvrm_sem_pool_release(cl);
	nvrm_event_release(cl);
	while (cl->mems != NULL)
		nvrm_mem_free(cl->mems);
	/* Mappings whose unmap was refused while their object was freed: the
	 * RM client goes away with everything in it below. */
	while ((g = cl->gmaps) != NULL) {
		cl->gmaps = g->next;
		free(g);
	}
	while ((r = cl->reserves) != NULL) {
		cl->reserves = r->next;
		rc = cl->mops->va_release(r->b, nvrm_owner_is_me(&cl->owner),
		    cl->errmsg, sizeof(cl->errmsg));
		if (rc != NVRM_OK) {
			nvrm_mem_count_failed(cl, rc);
			/* The backend record goes with the client: a release
			 * that was refused cannot be retried after the close. */
			cl->mops->res_forget(r->b);
		}
		free(r);
	}
	free_pools(cl);
	nvrm_va_destroy(cl->low);
	nvrm_va_destroy(cl->va);
	(void)nvrm_live_del(&live_clients, cl);
	cl->mops->client_close(cl->bc);
	/* The channels whose release was deferred: the backend client is
	 * gone, so only their host-side records are freed. */
	nvrm_chan_free_deferred(cl);
	unlock_err(cl);
	client_free(cl);
}

/*
 * A message copied for the calling thread.  The text belongs to an object (a
 * client, a compute queue) and is written by whichever thread calls it, so a
 * reader copies it under that object's lock into a buffer of its own thread.
 * The buffer is one of a few per thread, chosen by the object: two objects
 * on one thread each keep their message until the thread has read the
 * messages of THREAD_MSG_SLOTS other objects since.  Every message is
 * THREAD_MSG_BYTES long.  The pointer is valid
 * until the thread asks for the message of the same object again.
 */
#define THREAD_MSG_SLOTS	8
#define THREAD_MSG_BYTES	NVRM_THREAD_MSG_BYTES

char *
nvrm_thread_buffer(const void *key)
{
	static __thread struct {
		const void	*key;
		char		text[THREAD_MSG_BYTES];
	} slot[THREAD_MSG_SLOTS];
	static __thread unsigned next;
	unsigned i;

	for (i = 0; i < THREAD_MSG_SLOTS; i++)
		if (slot[i].key == key)
			break;
	if (i == THREAD_MSG_SLOTS) {
		i = next++ % THREAD_MSG_SLOTS;
		slot[i].key = key;
		slot[i].text[0] = '\0';
	}
	return (slot[i].text);
}

const char *
nvrm_thread_msg(const void *key, pthread_mutex_t *mu, const char *text)
{
	char *copy = nvrm_thread_buffer(key);

	(void)pthread_mutex_lock(mu);
	memcpy(copy, text, THREAD_MSG_BYTES);
	(void)pthread_mutex_unlock(mu);
	copy[THREAD_MSG_BYTES - 1] = '\0';
	return (copy);
}

/*
 * The message of the client's last call, copied under the client's lock into
 * a buffer of the calling thread that belongs to this client: two clients of
 * one thread each keep their own message.
 */
const char *
nvrm_client_errmsg(const nvrm_client *cl)
{
	nvrm_client *c = (nvrm_client *)(uintptr_t)cl;

	_Static_assert(sizeof(cl->errmsg) == THREAD_MSG_BYTES,
	    "a message is as long as a thread's copy of it");
	return (nvrm_thread_msg(cl, &c->errlock, cl->errmsg));
}

/* The structure grew after NVRM_1.1 (live_channels, channels_created): a
 * caller built against NVRM_1.1 passes the size up to live_channels and gets
 * only that much back.  A size of 0 means this version's structure, so a
 * caller that zero-inits the structure and asks for the stats gets every
 * member. */
int
nvrm_client_stats_get(nvrm_client *cl, nvrm_client_stats *st)
{
	const size_t v11 = offsetof(nvrm_client_stats, live_channels);
	nvrm_client_stats full;
	size_t want = st->size == 0 ? sizeof(full) : st->size;

	if (want != sizeof(full) && want != v11)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_client_stats.size must "
		    "be 0 (the full size), sizeof(nvrm_client_stats) or the "
		    "NVRM_1.1 size (offsetof live_channels)"));
	nvrm_client_clear_err(cl);
	lock_client(cl);
	full = cl->st;
	full.size = (uint32_t)want;
	full.spare_descriptors = cl->pool[NVRM_DESC_MAP].n +
	    cl->pool[NVRM_DESC_MAP_CTL].n + cl->pool[NVRM_DESC_EXPORT].n;
	unlock_client(cl);
	memcpy(st, &full, want);
	return (NVRM_OK);
}

int
nvrm_client_va_limit(nvrm_client *cl, enum nvrm_va_use use, uint64_t *limit)
{
	if (cl == NULL || limit == NULL)
		return (NVRM_E_INVAL);
	*limit = nvrm_va_limit_of_use(cl->va_class, use);
	return (NVRM_OK);
}

int
nvrm_vaspace_info_get(nvrm_client *cl, nvrm_vaspace_info *info)
{
	if (!size_ok(info->size, sizeof(*info)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_vaspace_info.size must "
		    "be 0 or sizeof(nvrm_vaspace_info)"));
	nvrm_client_clear_err(cl);
	lock_client(cl);
	info->size = sizeof(*info);
	info->base = cl->va_base;
	info->end = cl->va_end;
	info->free_bytes = nvrm_va_free_bytes(cl->va) +
	    (cl->low != NULL ? nvrm_va_free_bytes(cl->low) : 0);
	unlock_client(cl);
	return (NVRM_OK);
}
