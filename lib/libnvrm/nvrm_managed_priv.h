/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_managed_priv.h - what the files of the managed session share
 *   (nvrm_mem_managed*.c).
 *
 * One session is one UVM VA space (one descriptor of the UVM device, bound to
 * the process by a second descriptor) and the GPUs registered in it.  The
 * core owns the bookkeeping and the order of the steps; the backend's
 * nvrm_uvm_ops only talks to the device.  The core names no chip.
 *
 * The order of a registration, and of the release in the reverse order:
 *   node_open, initialize, mm_bind, then per GPU gpu_register,
 *   vaspace_register, (the page-directory handover is verified),
 *   chan_register; then the ranges: a reservation in the VA allocator of
 *   every GPU's client, range_map.
 *
 * Locking: the session's lock is taken before any client's lock, never after.
 */
#ifndef NVRM_MANAGED_PRIV_H
#define NVRM_MANAGED_PRIV_H

#include <nvrm/nvrm_managed.h>

#include "nvrm_internal.h"
#include "nvrm_mem_priv.h"

#define NVRM_MANAGED_MSG	NVRM_MANAGED_ERRLEN
/* How many candidate addresses a placement tries before it gives up: a
 * candidate the CPU address space already uses is skipped. */
#define NVRM_MANAGED_TRIES	16

/* The steps a GPU has been taken through. */
enum nvrm_managed_gstate {
	NVRM_MG_NEW,		/* nothing registered */
	NVRM_MG_GPU,		/* the GPU is registered */
	NVRM_MG_VASPACE,	/* ... and its VA space */
	NVRM_MG_READY		/* ... and the handover was verified */
};

typedef struct nvrm_managed_chan {
	struct nvrm_managed_chan *next;
	nvrm_chan	*ch;
	nvrm_uvm_chan	uc;
	unsigned	held;		/* the holds of the drains of this call (nvrm_chan_hold) */
} nvrm_managed_chan;

typedef struct nvrm_managed_gpu {
	struct nvrm_managed_gpu *next;
	nvrm_client	*cl;
	nvrm_uvm_gpu	g;
	int		state;		/* enum nvrm_managed_gstate */
	nvrm_managed_chan *chans;	/* newest first */
	unsigned	nchans;
} nvrm_managed_gpu;

typedef struct nvrm_managed_range {
	struct nvrm_managed_range *next;
	uint64_t	addr, requested, length;
} nvrm_managed_range;

struct nvrm_managed {
	nvrm_live	live;		/* first: the set of live sessions */
	const nvrm_uvm_ops *ops;
	nvrm_buvm	*b;
	nvrm_owner	owner;
	pthread_mutex_t	lock;
	/* the hooks that hold the session, and whether it is closed (the
	 * memory goes with the last of them): guarded by the refs lock */
	unsigned	refs;
	int		closed;
	nvrm_managed_gpu *gpus;		/* newest first */
	unsigned	ngpus, nchans, nranges;
	unsigned	nheld;		/* the channels a drain of this call holds */
	nvrm_managed_range *ranges;
	uint64_t	requested_bytes, mapped_bytes;
	char		errmsg[NVRM_MANAGED_MSG];
	/* the first refusal of a close, and what it said */
	int		first;
	char		first_msg[NVRM_MANAGED_MSG];
};

/* The first error of a sequence of steps that all run. */
void	nvrm_managed_keep_first(nvrm_managed *m, int *first, int rc);
/* The session's message into a caller's buffer. */
void	nvrm_managed_copy_msg(const nvrm_managed *m, char *err, size_t errlen);
/* A failure: the message is the session's. */
int	nvrm_managed_fail(nvrm_managed *m, int rc, const char *fmt, ...)
	    __printflike(3, 4);
/* The message a backend step wrote, kept as the session's. */
int	nvrm_managed_step_fail(nvrm_managed *m, int rc, const char *what,
	    const char *detail);
int	nvrm_managed_is_live(const nvrm_managed *m);
/* A reference for a hook; 0 when the session is closed. */
int	nvrm_managed_enter(nvrm_managed *m);
void	nvrm_managed_leave(nvrm_managed *m);
int	nvrm_managed_acquire(nvrm_managed *m);
void	nvrm_managed_unref(nvrm_managed *m);
nvrm_managed_gpu *nvrm_managed_gpu_find(nvrm_managed *m,
	    const nvrm_client *cl);
/* Release one GPU's registrations in reverse order; the first error. */
int	nvrm_managed_gpu_release(nvrm_managed *m, nvrm_managed_gpu *g,
	    int force);
/* Remove a GPU from the session with the session lock held (nvrm_mem_managed_gpu.c). */
int	nvrm_managed_gpu_remove_locked(nvrm_managed *m, nvrm_managed_gpu *g,
	    int force);
/* The registrations of a new GPU, with the handover verified and its channel
 * registered (nvrm_mem_managed_handover.c); a failure leaves the caller to
 * release what the GPU's state says was done. */
int	nvrm_managed_gpu_steps(nvrm_managed *m, nvrm_managed_gpu *g,
	    nvrm_chan *ch);
/* Page-directory handover verification (nvrm_mem_managed_verify.c). */
typedef struct nvrm_managed_snap nvrm_managed_snap;
nvrm_managed_snap *nvrm_managed_snap_take(nvrm_client *cl);
int	nvrm_managed_snap_same(nvrm_managed_snap *s, char *why, size_t whylen);
void	nvrm_managed_snap_free(nvrm_managed_snap *s);
int	nvrm_managed_snap_busy(const nvrm_managed_snap *s);
/* Ranges (nvrm_mem_managed_range.c). */
int	nvrm_managed_ranges_release(nvrm_managed *m);
int	nvrm_managed_ranges_adopt(nvrm_managed *m, nvrm_client *cl);
void	nvrm_managed_ranges_drop_client(nvrm_managed *m, nvrm_client *cl);
/* The channels (nvrm_mem_managed_chan.c). */
int	nvrm_managed_chan_add(nvrm_managed *m, nvrm_managed_gpu *g, nvrm_chan *ch);
int	nvrm_managed_chan_give(nvrm_managed *m, nvrm_managed_gpu *g,
	    nvrm_managed_chan *c, int force);
int	nvrm_managed_drain(nvrm_managed *m);
int	nvrm_managed_drain_gpu(nvrm_managed *m, nvrm_managed_gpu *g);
/* Give back the holds of the drains of this call (leave does it). */
void	nvrm_managed_resume(nvrm_managed *m);
/* The detach hooks of the client and the channel are in nvrm_support.h. */

#endif
