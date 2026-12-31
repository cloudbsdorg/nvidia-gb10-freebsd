/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan_create.c - channel creation: checks, the ring and semaphore
 *   memory, unwind.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"

#include "nvrm_chan_priv.h"

static int
check_create(nvrm_chan *ch, const nvrm_chan_params *p)
{
	nvrm_client *cl = ch->cl;
	uint32_t entries;

	if (!nvrm_chan_size_ok(p->size, sizeof(*p)))
		return (nvrm_chan_fail_locked(cl, NVRM_E_INVAL,
		    "nvrm_chan_params.size "
		    "must be 0 or sizeof(nvrm_chan_params)"));
	if (p->engines == 0 || (p->engines & ~NVRM_ENG_KNOWN) != 0)
		return (nvrm_chan_fail_locked(cl, NVRM_E_INVAL,
		    "engines must be a "
		    "nonzero subset of NVRM_ENG_KNOWN"));
	if (p->flags != 0)
		return (nvrm_chan_fail_locked(cl, NVRM_E_INVAL,
		    "unknown channel flags"));
	entries = p->entries != 0 ? p->entries : NVRM_CHAN_ENTRIES_DEFAULT;
	if (entries < NVRM_CHAN_ENTRIES_MIN ||
	    entries > NVRM_CHAN_ENTRIES_MAX || (entries & (entries - 1)) != 0)
		return (nvrm_chan_fail_locked(cl, NVRM_E_INVAL,
		    "entries must be a "
		    "power of two between %u and %u", NVRM_CHAN_ENTRIES_MIN,
		    NVRM_CHAN_ENTRIES_MAX));
	ch->engines = p->engines;
	ch->entries = entries;
	ch->runlist = (p->engines & (NVRM_ENG_3D | NVRM_ENG_COMPUTE |
	    NVRM_ENG_I2M | NVRM_ENG_2D)) != 0 ? NVRM_RUNLIST_GRAPHICS :
	    NVRM_RUNLIST_COPY;
	return (NVRM_OK);
}

void
nvrm_chan_create_unwind(nvrm_chan *ch)
{
	if (ch->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(ch->mem);
	if (ch->mem != NULL)
		nvrm_mem_free(ch->mem);
	if (ch->ring_va != 0)
		(void)nvrm_va_release(ch->cl, ch->ring_va);
}

/*
 * The ring and the release segments are read-only for the GPU: a pushbuffer
 * that writes there faults the channel instead of rewriting later work.  The
 * progress semaphore is a mapping of its own page of the same object,
 * read-write.
 */
static int
create_memory(nvrm_chan *ch)
{
	nvrm_client *cl = ch->cl;
	uint64_t bytes = NVRM_CHAN_BYTES(ch->entries);
	uint64_t sem_off = NVRM_CHAN_SEM_OFF(ch->entries);
	nvrm_va_params vp = { .bytes = bytes };
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = bytes };
	nvrm_gpu_map_params gp;
	int rc;

	/* the release segments of the ring are pushbuffers named by GP entries,
	 * which hold 40 bits of address (GP_ENTRY0_GET 31:2, GP_ENTRY1_GET_HI
	 * 7:0 in every host class header, cl506f to clca6f): the memory goes
	 * below 2^40, wherever the RM places the rest */
	rc = nvrm_va_reserve_below(cl, &vp, 1ULL << NVRM_GP_ENTRY_VA_BITS,
	    &ch->ring_va);
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(cl, &mp, &ch->mem);
	if (rc != NVRM_OK)
		return (rc);
	gp = (nvrm_gpu_map_params){ .va = ch->ring_va, .length = sem_off,
	    .flags = NVRM_MAP_READ_ONLY };
	rc = nvrm_mem_map_gpu(ch->mem, &gp);
	if (rc != NVRM_OK)
		return (rc);
	ch->sem_va = ch->ring_va + sem_off;
	gp = (nvrm_gpu_map_params){ .va = ch->sem_va, .offset = sem_off,
	    .length = NVRM_CHAN_PAGE };
	rc = nvrm_mem_map_gpu(ch->mem, &gp);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_map_cpu(ch->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    &ch->cpu);
	if (rc != NVRM_OK)
		return (rc);
	memset(ch->cpu, 0, bytes);
	return (NVRM_OK);
}

/* Free the core record: the memory it owned is already released. */
void
nvrm_chan_free(nvrm_chan *ch)
{
	(void)pthread_cond_destroy(&ch->turn);
	(void)pthread_mutex_destroy(&ch->lock);
	free(ch->slot_point);
	free(ch);
}

/* A backend must be able to destroy a channel, to stop one whose destroy
 * was refused, and to forget the record of a channel it did not destroy. */
static int
chan_ops_ready(const nvrm_chan_ops *ops)
{
	return (ops->destroy != NULL && ops->quiesce != NULL &&
	    ops->forget != NULL);
}

static int
create_locked(nvrm_client *cl, const nvrm_chan_params *p, nvrm_chan **chp)
{
	nvrm_bchan_cfg cfg;
	nvrm_chan *ch;
	char saved[sizeof(cl->errmsg)];
	int rc;

	cl->errmsg[0] = '\0';
	rc = nvrm_chan_owner_check_locked(cl);
	if (rc != NVRM_OK)
		return (rc);
	if (cl->ops->chan == NULL)
		return (nvrm_chan_fail_locked(cl, NVRM_E_NOTSUP,
		    "the backend has no "
		    "channels"));
	if (!chan_ops_ready(cl->ops->chan))
		return (nvrm_chan_fail_locked(cl, NVRM_E_NOTSUP,
		    "the backend has no "
		    "channel destroy, quiesce or forget operation"));
	ch = NVRM_CALLOC(1, sizeof(*ch));
	if (ch == NULL)
		return (nvrm_chan_fail_locked(cl, NVRM_E_NOMEM,
		    "out of memory"));
	ch->cl = cl;
	(void)pthread_mutex_init(&ch->lock, NULL);
	nvrm_chan_init_turn(ch);
	rc = check_create(ch, p);
	if (rc != NVRM_OK)
		goto bad;
	ch->slot_point = NVRM_CALLOC(ch->entries, sizeof(*ch->slot_point));
	if (ch->slot_point == NULL) {
		rc = nvrm_chan_fail_locked(cl, NVRM_E_NOMEM, "out of memory");
		goto bad;
	}
	if (!cl->allow_map) {
		rc = nvrm_chan_fail_locked(cl, NVRM_E_DENIED,
		    "open the client with "
		    "NVRM_OPEN_ALLOW_MAP to create a channel");
		goto bad;
	}
	if (ch->runlist == NVRM_RUNLIST_GRAPHICS &&
	    (ch->engines & NVRM_ENG_COPY) != 0 &&
	    !cl->ops->chan->copy_on_graphics) {
		rc = nvrm_chan_fail_locked(cl, NVRM_E_NOTSUP,
		    "the backend cannot bind "
		    "the copy class on a graphics-runlist channel");
		goto bad;
	}
	rc = create_memory(ch);
	if (rc != NVRM_OK)
		goto bad;
	cfg = (nvrm_bchan_cfg){ .engines = ch->engines, .entries = ch->entries,
	    .runlist = ch->runlist, .ring_va = ch->ring_va, .core = ch };
	rc = cl->ops->chan->create(cl->bc, &cfg, &ch->b, &ch->info,
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK)
		goto bad;
	ch->state = NVRM_CHAN_ALIVE;
	(void)pthread_rwlock_wrlock(&cl->chanlist);
	ch->next = cl->channels;
	cl->channels = ch;
	(void)pthread_rwlock_unlock(&cl->chanlist);
	cl->st.live_channels++;
	cl->st.channels_created++;
	*chp = ch;
	return (NVRM_OK);

bad:
	strlcpy(saved, cl->errmsg, sizeof(saved));
	nvrm_chan_create_unwind(ch);
	nvrm_chan_free(ch);
	strlcpy(cl->errmsg, saved, sizeof(cl->errmsg));
	return (rc);
}

int
nvrm_chan_create(nvrm_client *cl, const nvrm_chan_params *p, nvrm_chan **chp)
{
	int rc;

	*chp = NULL;
	(void)pthread_mutex_lock(&cl->errlock);
	rc = create_locked(cl, p, chp);
	(void)pthread_mutex_unlock(&cl->errlock);
	return (rc);
}
