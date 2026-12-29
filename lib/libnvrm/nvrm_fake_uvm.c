/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_uvm.c - the fake backend's UVM device transport and its test
 *   controls.  See nvrm_fake.h.
 */
#include <sys/mman.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"
#include "nvrm_fake_chan_priv.h"
#include "nvrm_uvm_abi.h"

#define LOG_MAX		256
#define FAKE_UUID_FILL	0xa5

typedef struct fake_uvm_gpu {
	struct fake_uvm_gpu *next;
	uint8_t		uuid[NVRM_UVM_UUID_BYTES];
	int		vaspace;
	unsigned	nchans;
} fake_uvm_gpu;

typedef struct fake_uvm_map {
	struct fake_uvm_map *next;
	uint64_t	addr, bytes;
} fake_uvm_map;

struct nvrm_buvm {
	int		initialized, bound;
	fake_uvm_gpu	*gpus;
	fake_uvm_map	*maps;
};

static struct {
	unsigned	fail_nth[NVRM_FAKE_UVM_OP__COUNT];
	int		fail_how[NVRM_FAKE_UVM_OP__COUNT];
	int		missing, handover;
	uint64_t	skew;
	int		log[LOG_MAX];
	unsigned	nlog;
	nvrm_fake_uvm_stats st;
} F;

void (*nvrm_fake_uvm_hook)(int op);

void
nvrm_fake_uvm_fail(int op, unsigned nth, int how)
{
	if (op > 0 && op < NVRM_FAKE_UVM_OP__COUNT) {
		F.fail_nth[op] = nth;
		F.fail_how[op] = how;
	}
}

void
nvrm_fake_uvm_node_missing(int on)
{
	F.missing = on;
}

void
nvrm_fake_uvm_handover(int mode)
{
	F.handover = mode;
}

void
nvrm_fake_uvm_map_skew(uint64_t delta)
{
	F.skew = delta;
}

unsigned
nvrm_fake_uvm_log(int *ops, unsigned max)
{
	unsigned n = F.nlog < max ? F.nlog : max;

	memcpy(ops, F.log, n * sizeof(*ops));
	return (n);
}

void
nvrm_fake_uvm_log_clear(void)
{
	F.nlog = 0;
}

void
nvrm_fake_uvm_stats_get(nvrm_fake_uvm_stats *st)
{
	*st = F.st;
}

void
nvrm_fake_uvm_reset(void)
{
	memset(F.fail_nth, 0, sizeof(F.fail_nth));
	memset(F.fail_how, 0, sizeof(F.fail_how));
	F.missing = F.handover = 0;
	nvrm_fake_uvm_hook = NULL;
	F.skew = 0;
	F.nlog = 0;
}

/* The call is logged; 0, or the error of an injected failure. */
static int
begin(int op, char *err, size_t errlen)
{
	if (nvrm_fake_uvm_hook != NULL)
		nvrm_fake_uvm_hook(op);
	int failed = F.fail_nth[op] != 0 && --F.fail_nth[op] == 0;
	int how = F.fail_how[op] & NVRM_FAKE_UVM_FAIL_KIND_MASK;

	if (failed && (F.fail_how[op] & NVRM_FAKE_UVM_FAIL_STICKY) != 0)
		F.fail_nth[op] = 1;
	if (F.nlog < LOG_MAX)
		F.log[F.nlog++] = failed ? -op : op;
	if (!failed)
		return (NVRM_OK);
	if (how == NVRM_FAKE_UVM_FAIL_AGAIN) {
		snprintf(err, errlen, "the module was busy (injected): "
		    "repeat the call");
		return (NVRM_E_AGAIN);
	}
	if (how == NVRM_FAKE_UVM_FAIL_BUSY) {
		snprintf(err, errlen, "the address is in use (injected)");
		return (NVRM_E_BUSY);
	}
	if (how == NVRM_FAKE_UVM_FAIL_SYSCALL) {
		snprintf(err, errlen, "the system call failed: %s "
		    "(injected, errno %d)", strerror(EIO), EIO);
		return (NVRM_E_IO);
	}
	snprintf(err, errlen, "the module refused it (rmStatus %#x, "
	    "injected)", NVRM_UVM_ERR_INVALID_ARGUMENT);
	return (NVRM_E_RM);
}

static int
status(char *err, size_t errlen, unsigned st, const char *why)
{
	snprintf(err, errlen, "the module refused it (rmStatus %#x): %s", st,
	    why);
	return (NVRM_E_RM);
}

static fake_uvm_gpu *
gpu_find(nvrm_buvm *s, const nvrm_uvm_gpu *g)
{
	fake_uvm_gpu *x;

	for (x = s->gpus; x != NULL; x = x->next)
		if (memcmp(x->uuid, g->uuid, sizeof(x->uuid)) == 0)
			return (x);
	return (NULL);
}

static int
fake_gpu_uuid(nvrm_bclient *bc, uint8_t uuid[16], char *err, size_t errlen)
{
	uint32_t id = bc->dev->id;
	int rc = begin(NVRM_FAKE_UVM_OP_GPU_UUID, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	memset(uuid, FAKE_UUID_FILL, NVRM_UVM_UUID_BYTES);
	memcpy(uuid, &id, sizeof(id));
	return (NVRM_OK);
}

static int
fake_node_open(nvrm_buvm **sp, char *err, size_t errlen)
{
	nvrm_buvm *s;
	int rc = begin(NVRM_FAKE_UVM_OP_NODE_OPEN, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	if (F.missing) {
		snprintf(err, errlen, "%s: %s", NVRM_UVM_PATH,
		    strerror(ENOENT));
		return (NVRM_E_OPEN);
	}
	s = NVRM_CALLOC(1, sizeof(*s));
	if (s == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	F.st.nodes++;
	*sp = s;
	return (NVRM_OK);
}

static int
fake_initialize(nvrm_buvm *s, uint64_t flags, char *err, size_t errlen)
{
	int rc = begin(NVRM_FAKE_UVM_OP_INITIALIZE, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	if ((flags & ~(uint64_t)NVRM_UVM_INIT_KNOWN) != 0 || s->initialized)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "bad flags or initialized already"));
	s->initialized = 1;
	F.st.init_flags = flags;
	return (NVRM_OK);
}

static int
fake_mm_bind(nvrm_buvm *s, char *err, size_t errlen)
{
	int rc = begin(NVRM_FAKE_UVM_OP_MM_BIND, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	if (!s->initialized || s->bound)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "the descriptor is not initialized, or bound already"));
	s->bound = 1;
	F.st.bound++;
	return (NVRM_OK);
}

static int
fake_gpu_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	fake_uvm_gpu *x;
	int rc = begin(NVRM_FAKE_UVM_OP_GPU_REGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	if (!s->initialized || !s->bound || gpu_find(s, g) != NULL)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "the session is not ready, or the GPU is registered"));
	x = NVRM_CALLOC(1, sizeof(*x));
	if (x == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	memcpy(x->uuid, g->uuid, sizeof(x->uuid));
	x->next = s->gpus;
	s->gpus = x;
	F.st.gpus++;
	return (NVRM_OK);
}

/* The handover as the mode says: the client's own objects change. */
static void
handover(const nvrm_uvm_gpu *g)
{
	static const uint8_t junk[16] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	fake_obj *o;
	nvrm_bchan *b;

	if (F.handover == NVRM_FAKE_UVM_HANDOVER_CLOBBER)
		for (o = g->bc->dev->objs; o != NULL; o = o->next)
			(void)pwrite(g->bc->dev->fd, junk, sizeof(junk),
			    o->off + o->bytes / 2);
	if (F.handover == NVRM_FAKE_UVM_HANDOVER_KILL_CHANNEL) {
		pthread_mutex_lock(&nvrm_fake_chan_lock);
		for (b = nvrm_fake_chan_list; b != NULL; b = b->next)
			if (b->core->cl->bc == g->bc)
				nvrm_fake_chan_raise_fault(b,
				    NVRM_FAKE_CHAN_ERR_MMU);
		pthread_mutex_unlock(&nvrm_fake_chan_lock);
	}
}

static int
fake_vaspace_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	fake_uvm_gpu *x;
	int rc = begin(NVRM_FAKE_UVM_OP_VASPACE_REGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	x = gpu_find(s, g);
	if (x == NULL || x->vaspace)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "the GPU is not registered, or its VA space is"));
	x->vaspace = 1;
	F.st.vaspaces++;
	handover(g);
	return (NVRM_OK);
}

static int
fake_chan_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, const nvrm_uvm_chan *c,
    char *err, size_t errlen)
{
	fake_uvm_gpu *x;
	int rc = begin(NVRM_FAKE_UVM_OP_CHAN_REGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	x = gpu_find(s, g);
	if (x == NULL || !x->vaspace || c->b == NULL || c->base == 0 ||
	    c->length == 0)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "the GPU has no VA space, or the channel is empty"));
	x->nchans++;
	F.st.chans++;
	return (NVRM_OK);
}

static int
fake_chan_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g, const nvrm_uvm_chan *c,
    char *err, size_t errlen)
{
	fake_uvm_gpu *x;
	int rc = begin(NVRM_FAKE_UVM_OP_CHAN_UNREGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	x = gpu_find(s, g);
	if (x == NULL || x->nchans == 0)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "no such channel is registered"));
	x->nchans--;
	F.st.chans--;
	return (NVRM_OK);
}

static int
fake_vaspace_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	fake_uvm_gpu *x;
	int rc = begin(NVRM_FAKE_UVM_OP_VASPACE_UNREGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	x = gpu_find(s, g);
	if (x == NULL || !x->vaspace || x->nchans != 0)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "no VA space, or channels still registered"));
	x->vaspace = 0;
	F.st.vaspaces--;
	return (NVRM_OK);
}

static int
fake_gpu_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	fake_uvm_gpu *x, **pp;
	int rc = begin(NVRM_FAKE_UVM_OP_GPU_UNREGISTER, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	x = gpu_find(s, g);
	if (x == NULL || x->vaspace)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "the GPU is not registered, or its VA space is"));
	for (pp = &s->gpus; *pp != x; pp = &(*pp)->next)
		;
	*pp = x->next;
	free(x);
	F.st.gpus--;
	return (NVRM_OK);
}

static int
fake_range_map(nvrm_buvm *s, uint64_t addr, uint64_t bytes, uint64_t *got,
    char *err, size_t errlen)
{
	fake_uvm_map *mp;
	void *p;
	int e;
	int rc = begin(NVRM_FAKE_UVM_OP_RANGE_MAP, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	if (s->gpus == NULL)
		return (status(err, errlen, NVRM_UVM_ERR_INVALID_ARGUMENT,
		    "no GPU is registered"));
	mp = NVRM_CALLOC(1, sizeof(*mp));
	if (mp == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	p = mmap((void *)(uintptr_t)(addr + F.skew), bytes,
	    PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);
	if (p == MAP_FAILED) {
		e = errno;	/* before anything else can change it */
		free(mp);
		snprintf(err, errlen, "mmap at %#jx: %s", (uintmax_t)addr,
		    strerror(e));
		return (nvrm_mmap_range_taken(addr, e) ? NVRM_E_BUSY :
		    NVRM_E_IO);
	}
	mp->addr = (uint64_t)(uintptr_t)p;
	mp->bytes = bytes;
	mp->next = s->maps;
	s->maps = mp;
	F.st.maps++;
	*got = mp->addr;
	return (NVRM_OK);
}

static int
fake_range_unmap(nvrm_buvm *s, uint64_t addr, uint64_t bytes, char *err,
    size_t errlen)
{
	fake_uvm_map *x, **pp;
	int rc = begin(NVRM_FAKE_UVM_OP_RANGE_UNMAP, err, errlen);

	if (rc != NVRM_OK)
		return (rc);
	for (pp = &s->maps; *pp != NULL; pp = &(*pp)->next)
		if ((*pp)->addr == addr && (*pp)->bytes == bytes)
			break;
	x = *pp;
	if (x == NULL) {
		snprintf(err, errlen, "no mapping of %ju bytes at %#jx",
		    (uintmax_t)bytes, (uintmax_t)addr);
		return (NVRM_E_IO);
	}
	*pp = x->next;
	(void)munmap((void *)(uintptr_t)x->addr, x->bytes);
	free(x);
	F.st.maps--;
	return (NVRM_OK);
}

static int
fake_mm_unbind(nvrm_buvm *s, int owner, char *err, size_t errlen)
{
	int rc = begin(NVRM_FAKE_UVM_OP_MM_UNBIND, err, errlen);

	(void)owner;
	if (s->bound)
		F.st.bound--;
	s->bound = 0;
	return (rc);
}

static int
fake_node_close(nvrm_buvm *s, int owner, char *err, size_t errlen)
{
	int rc = begin(NVRM_FAKE_UVM_OP_NODE_CLOSE, err, errlen);

	/* The descriptor's release frees what the session still holds, as
	 * the module does: a leak of the library's own shows in the counters
	 * only when it left something registered. */
	while (s->maps != NULL) {
		fake_uvm_map *x = s->maps;

		s->maps = x->next;
		F.st.leaked++;
		if (owner)
			(void)munmap((void *)(uintptr_t)x->addr, x->bytes);
		free(x);
		F.st.maps--;
	}
	while (s->gpus != NULL) {
		fake_uvm_gpu *x = s->gpus;

		s->gpus = x->next;
		F.st.leaked++;
		F.st.chans -= x->nchans;
		F.st.vaspaces -= x->vaspace;
		F.st.gpus--;
		free(x);
	}
	if (s->bound)
		F.st.bound--;
	F.st.nodes--;
	free(s);
	return (rc);
}

const nvrm_uvm_ops nvrm_fake_uvm_ops = {
	.gpu_uuid = fake_gpu_uuid,
	.node_open = fake_node_open,
	.initialize = fake_initialize,
	.mm_bind = fake_mm_bind,
	.gpu_register = fake_gpu_register,
	.vaspace_register = fake_vaspace_register,
	.chan_register = fake_chan_register,
	.chan_unregister = fake_chan_unregister,
	.vaspace_unregister = fake_vaspace_unregister,
	.gpu_unregister = fake_gpu_unregister,
	.range_map = fake_range_map,
	.range_unmap = fake_range_unmap,
	.mm_unbind = fake_mm_unbind,
	.node_close = fake_node_close,
};
