/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan.c - the channel's reports, destroy and the release of held
 *   channels at client close.
 */
#include <sys/mman.h>

#include <stdint.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"

#include "nvrm_chan_priv.h"

int
nvrm_chan_status_get(nvrm_chan *ch, nvrm_chan_status *st)
{
	nvrm_client_clear_err(ch->cl);
	if (!nvrm_chan_size_ok(st->size, sizeof(*st)))
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "nvrm_chan_status.size "
		    "must be 0 or sizeof(nvrm_chan_status)"));
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_refresh_all(ch);
	st->size = sizeof(*st);
	st->state = __atomic_load_n(&ch->state, __ATOMIC_ACQUIRE);
	st->error = __atomic_load_n(&ch->error, __ATOMIC_ACQUIRE);
	st->gp_get = __atomic_load_n(&ch->gp_get, __ATOMIC_ACQUIRE);
	st->gp_put = ch->gp_put;
	st->reserved = 0;
	st->submitted = ch->submitted;
	st->completed = ch->completed;
	(void)pthread_mutex_unlock(&ch->lock);
	return (NVRM_OK);
}

int
nvrm_chan_info_get(const nvrm_chan *ch, nvrm_chan_info *info)
{
	nvrm_client_clear_err(ch->cl);
	if (!nvrm_chan_size_ok(info->size, sizeof(*info)))
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "nvrm_chan_info.size "
		    "must be 0 or sizeof(nvrm_chan_info)"));
	info->size = sizeof(*info);
	info->engines = ch->engines;
	info->entries = ch->entries;
	info->runlist = ch->runlist;
	info->cls_gpfifo = ch->info.cls_gpfifo;
	memcpy(info->subch_class, ch->info.subch_class,
	    sizeof(info->subch_class));
	info->sem_va = ch->sem_va;
	return (NVRM_OK);
}

/*
 * The parameters the RM was given for the last channel allocation this
 * client submitted, whether the RM took them or refused them: the caller
 * prints them when the RM refused, so the boot log says what the RM was
 * given.  The parameters do not say which field the RM refused: only the
 * status of the allocation does, and the caller has it.
 *
 * The backend holds them; a backend that keeps none says so, and a client
 * that submitted none is told so too (NVRM_E_NOENT), so that "nothing was
 * submitted" and "everything was submitted" are not the same answer.
 */
#define ALLOC_NOSUP_MSG "this backend does not record the parameters of a " \
	"channel allocation: run against the RM backend to see them"

int
nvrm_chan_alloc_get(nvrm_client *cl, nvrm_chan_alloc *out)
{
	int rc;

	nvrm_client_clear_err(cl);
	if (out == NULL)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_chan_alloc_get() wants a "
		    "structure to fill"));
	if (!nvrm_chan_size_ok(out->size, sizeof(*out)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_chan_alloc.size "
		    "must be 0 or sizeof(nvrm_chan_alloc)"));
	if (cl->ops->chan == NULL || cl->ops->chan->alloc_get == NULL)
		return (nvrm_client_fail(cl, NVRM_E_NOTSUP, ALLOC_NOSUP_MSG));
	rc = cl->ops->chan->alloc_get(cl->bc, out);
	if (rc == NVRM_E_NOENT)
		return (nvrm_client_fail(cl, rc,
		    "this client submitted no channel "
		    "allocation to the RM"));
	if (rc == NVRM_E_NOTSUP)
		return (nvrm_client_fail(cl, rc, ALLOC_NOSUP_MSG));
	if (rc != NVRM_OK)
		return (nvrm_client_fail(cl, rc,
		    "the backend did not give the parameters "
		    "of the last channel allocation"));
	return (NVRM_OK);
}

/* A channel that is gone is no longer live.  A held channel is still live on
 * the device: it stays counted until the close drops it. */
static void
live_gone(nvrm_client *cl, int held)
{
	if (held == 0)
		cl->st.live_channels--;
}

/* The channel leaves the client's list first: no refresh of another channel
 * reaches a backend record that is going. */
static void
unlink_channel(nvrm_client *cl, nvrm_chan *ch, int mine)
{
	nvrm_chan **pp;

	if (mine)
		(void)pthread_rwlock_wrlock(&cl->chanlist);
	for (pp = &cl->channels; *pp != ch; pp = &(*pp)->next)
		;
	*pp = ch->next;
	if (mine)
		(void)pthread_rwlock_unlock(&cl->chanlist);
}

/*
 * Destroy a channel.  When the backend refuses to destroy its channel, the
 * ring memory and VA stay held (the backend may still use them) and so does
 * the core record, which the backend may still point to: the failure is
 * counted and its message kept, the channel moves to the client's held list,
 * and the client's close stops the channel and frees them.  A held channel
 * is still live on the device: it stays counted until the close drops it.
 */
void
nvrm_chan_destroy(nvrm_chan *ch)
{
	nvrm_client *cl;
	int held = 0;
	int mine;

	if (ch == NULL)
		return;
	cl = ch->cl;
	mine = nvrm_owner_is_me(&cl->owner);
	/* The destroy waits for the walkers that hold the channel: a walker
	 * that is this thread would wait for itself.  No path of the library
	 * destroys while it holds channels; this says so instead of hanging. */
	if (nvrm_chan_pins_here() != 0) {
		(void)nvrm_client_fail(cl, NVRM_E_BUSY, "this thread holds "
		    "channels of the client: a destroy would wait for itself");
		return;
	}
	if (nvrm_managed_chan_release(ch) != NVRM_OK)
		return;
	/* A fork child is the only thread there is: a lock another thread of
	 * the parent held at the fork is never released in the child, so the
	 * child takes none of them. */
	unlink_channel(cl, ch, mine);
	/* A walker that holds the channel (nvrm_chan_pin_all) is done before
	 * the backend record goes.  The walker takes the message lock in the
	 * status call it makes, so this call holds no lock of the client while
	 * it waits, and a caller that holds the message lock must not call
	 * destroy (the close of the client does not). */
	while (mine && __atomic_load_n(&ch->pins, __ATOMIC_ACQUIRE) != 0)
		sched_yield();
	if (mine)
		(void)pthread_mutex_lock(&cl->errlock);
	if (mine &&
	    cl->ops->chan->destroy(ch->b, cl->errmsg, sizeof(cl->errmsg)) !=
	    NVRM_OK) {
		cl->st.failed_releases++;
		held = 1;
	}
	if (!held)
		nvrm_chan_create_unwind(ch);
	live_gone(cl, held);
	if (held) {
		ch->next = cl->held;
		cl->held = ch;
	}
	if (mine)
		(void)pthread_mutex_unlock(&cl->errlock);
	if (held)
		return;
	nvrm_chan_free(ch);
}

/* The memory of a channel the device may still use.  No backend operation
 * is made here: the device may still read the ring, and the RM would free
 * the memory and unmap it under the device.  The memory and the
 * reservation leave the client's lists, so that the close of the client
 * does not release them through the backend; the ring memory, its mappings
 * and its VA stay as they are until the backend client closes. */
static void
defer_release(nvrm_client *cl, nvrm_chan *ch)
{
	nvrm_mem *m = ch->mem;
	nvrm_mem **pp;
	nvrm_reserve **rp;

	/* The memory leaves the client's list: the close of the client must
	 * not free it while the device may still use the ring. */
	for (pp = &cl->mems; *pp != NULL && *pp != m; pp = &(*pp)->next)
		;
	if (*pp != NULL)
		*pp = m->next;
	/* The reservation stays as well: its addresses must not be handed
	 * out again while the device may still write to them.  A reservation
	 * that is not on the list is not kept: there is nothing to defer. */
	for (rp = &cl->reserves; *rp != NULL && (*rp)->va != ch->ring_va;
	    rp = &(*rp)->next)
		;
	ch->deferred_res = *rp;
	if (*rp != NULL)
		*rp = (*rp)->next;
}

/* Drop the backend record of a channel.  It touches no device state, so a
 * fork child may do it too. */
static void
forget_record(nvrm_client *cl, nvrm_chan *ch)
{
	cl->ops->chan->forget(ch->b);
	ch->b = NULL;
}

/* The owner asks the device to stop a channel whose destroy was refused.
 * On success the device will not touch the ring, the USERD or the core
 * record again: the memory and the record are freed here.  When the device
 * refuses, it may still use the ring: the backend record is forgotten (a
 * local operation), the failure is counted, its message is kept, and the
 * memory waits for the close of the backend client. */
static void
release_held_owner(nvrm_client *cl, nvrm_chan *ch)
{
	char saved[sizeof(cl->errmsg)];
	int rc;

	rc = cl->ops->chan->quiesce(ch->b, cl->errmsg, sizeof(cl->errmsg));
	if (rc == NVRM_OK) {
		forget_record(cl, ch);
		nvrm_chan_create_unwind(ch);
		nvrm_chan_free(ch);
		cl->st.live_channels--;
		return;
	}
	strlcpy(saved, cl->errmsg, sizeof(saved));
	cl->st.failed_releases++;
	forget_record(cl, ch);
	defer_release(cl, ch);
	strlcpy(cl->errmsg, saved, sizeof(cl->errmsg));
	ch->next = cl->deferred;
	cl->deferred = ch;
}

/* A fork child owns no device state: it forgets the backend record (a
 * local operation) and drops the memory through the public memory calls,
 * which pass owner 0 there. */
static void
release_held_child(nvrm_client *cl, nvrm_chan *ch)
{
	forget_record(cl, ch);
	nvrm_chan_create_unwind(ch);
	nvrm_chan_free(ch);
	cl->st.live_channels--;
}

/* Client close: the channels whose destroy was refused.  The owner asks the
 * device to stop each of them; a fork child owns no device state and only
 * drops its own records. */
void
nvrm_chan_release_held(nvrm_client *cl)
{
	nvrm_chan *ch;

	while ((ch = cl->held) != NULL) {
		cl->held = ch->next;
		ch->next = NULL;
		if (nvrm_owner_is_me(&cl->owner))
			release_held_owner(cl, ch);
		else
			release_held_child(cl, ch);
	}
}

/*
 * A memory whose release was deferred to the close of the backend client:
 * the backend is gone, so the host-side records go here.  The GPU mappings
 * were never unmapped (the device may still be using them) and died with
 * the device; the CPU mappings are host mappings and go now.
 *
 * Time: O(m) in the number of CPU mappings of the object.
 */
static void
mem_free_deferred(nvrm_client *cl, nvrm_mem *m)
{
	nvrm_cmap *c;

	while ((c = m->cmaps) != NULL) {
		m->cmaps = c->next;
		(void)munmap((void *)(uintptr_t)c->addr, c->length);
		(void)close(c->fd);
		free(c);
		m->ncmaps--;
		cl->st.live_cpu_maps--;
	}
	cl->st.live_gpu_maps -= m->ngmaps;
	cl->st.live_mem--;
	cl->st.live_bytes -= m->bytes;
	free(m);
}

/* Client close, after the backend client is gone: the host-side records of
 * the channels whose release was deferred.  The ring memory, its mappings
 * and its VA were held until now; the core records go with them and the
 * counters end where they must.  Their backend records died with the
 * backend client, so they are forgotten now, with no device call. */
void
nvrm_chan_free_deferred(nvrm_client *cl)
{
	nvrm_bmem *b;
	nvrm_bres *rb;
	nvrm_chan *ch;

	while ((ch = cl->deferred) != NULL) {
		cl->deferred = ch->next;
		b = ch->mem->b;
		rb = ch->deferred_res != NULL ? ch->deferred_res->b : NULL;
		mem_free_deferred(cl, ch->mem);
		ch->mem = NULL;
		if (ch->deferred_res != NULL) {
			free(ch->deferred_res);
			ch->deferred_res = NULL;
			cl->st.live_reservations--;
		}
		cl->st.live_channels--;
		cl->mops->mem_forget(b);
		if (rb != NULL)
			cl->mops->res_forget(rb);
		nvrm_chan_free(ch);
	}
}
