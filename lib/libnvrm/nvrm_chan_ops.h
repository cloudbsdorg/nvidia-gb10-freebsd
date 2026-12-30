/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan_ops.h - the channel and event operations of a backend, the channel
 *   record and the waits.  Included only through nvrm_internal.h.
 */
#ifndef _NVRM_CHAN_OPS_H_
#define _NVRM_CHAN_OPS_H_

/*
 * The layout of a channel's memory object, named once.  The ring and the
 * release segments come first and are mapped read-only for the GPU; the
 * progress semaphore has a page of its own, mapped read-write, so the GPU
 * can write nothing but the semaphore.  e is the entry count.
 */
#define NVRM_CHAN_PAGE		4096ULL
/* One second in nanoseconds: the unit of the timeouts and of struct timespec. */
#define NVRM_NSEC_PER_SEC	1000000000ULL
/* One millisecond in nanoseconds: the unit of poll(2) and kevent(2) timeouts. */
#define NVRM_NSEC_PER_MSEC	1000000ULL
#define NVRM_CHAN_RING_OFF(e)	0ULL
#define NVRM_CHAN_RELEASE_OFF(e) ((uint64_t)(e) * 8)
#define NVRM_CHAN_SEG_BYTES	(NVRM_RELEASE_SEG_DWORDS * 4ULL)
#define NVRM_CHAN_SEG_OFF(e, i)	(NVRM_CHAN_RELEASE_OFF(e) + \
				    (uint64_t)(i) * NVRM_CHAN_SEG_BYTES)
#define NVRM_CHAN_SEM_OFF(e)	((NVRM_CHAN_SEG_OFF(e, e) + \
				    NVRM_CHAN_PAGE - 1) & ~(NVRM_CHAN_PAGE - 1))
#define NVRM_CHAN_BYTES(e)	(NVRM_CHAN_SEM_OFF(e) + NVRM_CHAN_PAGE)

/* The default sleep slice of a waiter, in nanoseconds. */
#define NVRM_CHAN_SLICE_DEFAULT_NS	100000000ULL
/* The RM backend has no wakeup for a channel's progress (no RM event is registered for it, and the pushbuffer asks for no
 * interrupt): its wait polls.  The schedule of one wait: a short spin first (a launch that is quick stays quick), then sleeps that
 * start at NVRM_RM_POLL_FIRST_NS, hold there for NVRM_RM_POLL_HOLD_NS of sleeping and then double up to NVRM_RM_POLL_CEILING_NS (a thread that waits a second for a long kernel wakes about a
 * thousand times, not twenty thousand); it starts again from the spin when the client made progress since the last look. */
#define NVRM_RM_SPIN_NS			20000ULL
#define NVRM_RM_POLL_FIRST_NS		50000ULL
/* The sleeps stay at NVRM_RM_POLL_FIRST_NS until this much sleeping has been done in one wait (NVK waits for every submit that signals
 * something and many of basalt's submits are far below 1 ms), and only then double up to the ceiling. */
#define NVRM_RM_POLL_HOLD_NS		2000000ULL
#define NVRM_RM_POLL_CEILING_NS		1000000ULL

/* Trace and barrier event codes: the barrier hook reports the first two, the
 * fake backend the others (tests). */
enum nvrm_chan_event {
	NVRM_CHAN_EV_BARRIER_NORMAL = 1,
	NVRM_CHAN_EV_BARRIER_DEVICE,
	NVRM_CHAN_EV_GP_PUT,
	NVRM_CHAN_EV_DOORBELL
};

/* A backend channel owns only the GPU-side operations; the core owns every
 * ring, ordering, validation and lifetime rule.  core is opaque to ordinary
 * backends and lets the fake find the client whose software GPU it runs. */
typedef struct nvrm_bchan nvrm_bchan;
typedef struct nvrm_bchan_cfg {
	uint32_t	engines, entries, runlist;
	uint64_t	ring_va;	/* GPU VA of the ring (entries*8 bytes) */
	nvrm_chan	*core;
} nvrm_bchan_cfg;
typedef struct nvrm_bchan_info {
	uint32_t	cls_gpfifo;
	uint32_t	subch_class[8];
} nvrm_bchan_info;
typedef struct nvrm_chan_ops {
	int	copy_on_graphics;
	int	(*create)(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg,
		    nvrm_bchan **b, nvrm_bchan_info *out, char *err,
		    size_t errlen);
	int	(*destroy)(nvrm_bchan *b, char *err, size_t errlen);
	/* The device side of a channel whose destroy was refused: it tries
	 * again to stop and free the channel on the device.  NVRM_OK means
	 * the device will not touch the ring, the USERD or the core record
	 * again; a failure means it may still use them. */
	int	(*quiesce)(nvrm_bchan *b, char *err, size_t errlen);
	/* Drop the backend record of a channel whose destroy was refused,
	 * without touching device state: the client is closing and the core
	 * is about to free the memory the record refers to.  It touches no
	 * device state, so a fork child may call it too. */
	void	(*forget)(nvrm_bchan *b);
	uint32_t (*gp_get)(nvrm_bchan *b);
	void	(*gp_put)(nvrm_bchan *b, uint32_t put);
	void	(*doorbell)(nvrm_bchan *b);
	uint32_t (*error)(nvrm_bchan *b);
	/* A count that changes whenever any channel of the client makes
	 * progress.  The core reads it before it checks, and wait() sleeps
	 * only while it still has that value, so progress between the check
	 * and the sleep is never lost. */
	uint64_t (*progress_gen)(nvrm_bclient *bc);
	int	(*wait)(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen);
	/* The parameters the RM was given for the last channel allocation the
	 * client submitted, whether the RM took them or refused them: the
	 * caller prints them when the RM refused.  A backend without the
	 * operation says so, and a client that submitted none is told so
	 * too (NVRM_E_NOENT). */
	int	(*alloc_get)(nvrm_bclient *bc, nvrm_chan_alloc *out);
} nvrm_chan_ops;

/*
 * The OS event of a client: a descriptor the waiter polls(2) for a wake,
 * and the trigger that raises one.  The backend owns the descriptor; the
 * core polls it and drains it.
 *
 * The descriptor is the device's own character device, so poll(2) on it is
 * the operating system's own answer.  A backend that has no device to poll
 * has no event: its clients cannot wait.
 */
typedef struct nvrm_bevent nvrm_bevent;
typedef struct nvrm_event_ops {
	/* Open the descriptor of one client.  The descriptor belongs to the
	 * event: close() gives it back. */
	int	(*open)(nvrm_bclient *bc, nvrm_bevent **bev, char *err,
		    size_t errlen);
	void	(*close)(nvrm_bevent *bev);
	/* The descriptor to poll(2). */
	int	(*fd)(nvrm_bevent *bev);
	/* Consume what arrived: the number of bytes, or -1 on failure. */
	int	(*drain)(nvrm_bevent *bev);
	/* Raise the wake. */
	int	(*trigger)(nvrm_bevent *bev);
} nvrm_event_ops;

/* One queued submitter; the queue is a FIFO under the channel lock. */
typedef struct nvrm_chan_waiter {
	struct nvrm_chan_waiter *next;
} nvrm_chan_waiter;

struct nvrm_chan {
	nvrm_client	*cl;
	struct nvrm_chan *next;
	nvrm_bchan	*b;
	nvrm_mem	*mem;
	/* The reservation of a channel whose release was deferred: it stays
	 * out of use until the backend client closes. */
	struct nvrm_reserve *deferred_res;
	void		*cpu;
	uint64_t	ring_va, sem_va;
	uint32_t	engines, entries, runlist;
	nvrm_bchan_info	info;
	pthread_mutex_t	lock;
	pthread_cond_t	turn;		/* the queue head changed or a waiter left */
	nvrm_chan_waiter *q_head, *q_tail;
	uint64_t	*slot_point;	/* per ring slot: the point of the batch
					 * that wrote it, 0 for a slot that
					 * was never written */
	uint32_t	gp_put;
	uint32_t	gp_get;		/* atomic: waiters refresh peer channels */
	uint32_t	state, error;	/* atomic for the same reason */
	uint64_t	submitted, completed;
	int		kick_pending;
	/* drains in progress (under lock): a submit is refused while it is
	 * not 0, so the point a drain waits for stays the last one */
	unsigned	hold;
	uint64_t	hold_gen;	/* holds taken so far: a submit that began before one is refused */
	struct nvrm_managed *managed;	/* the session it is registered in */
	unsigned	pins;		/* atomic: walkers of the client's list that
					 * hold the channel; destroy waits for 0 */
};

extern const nvrm_mem_ops nvrm_fake_mem_ops;
extern const nvrm_mem_ops nvrm_rm_mem_ops;
extern nvrm_chan_ops nvrm_fake_chan_ops;
/* The fake backend's OS event: a pipe per event, and the raise the fake
 * GPFIFO engine makes when the GPU releases a semaphore. */
extern nvrm_event_ops nvrm_fake_event_ops;
void	nvrm_fake_event_raise(nvrm_bclient *bc);
/* Test seam: the next event open fails, or the trigger does (0 disarms
 * both). */
extern void nvrm_fake_event_fail(int mode);
/* Test seam: called after a drain of the fake event, with the client the
 * event belongs to (NULL disables it). */
extern void (*nvrm_fake_event_drain_hook)(nvrm_bclient *bc);
/* Test seam: the next nth GPU reads of the fake channel fail (0 disarms
 * it).  A read error is not a fault: the channel stays alive. */
extern void nvrm_fake_chan_read_fail(unsigned nth);
/* Test seam: the fake device refuses to stop a channel whose destroy was
 * refused (0 disarms it). */
extern void nvrm_fake_chan_quiesce_fail(int on);
/* Client close: forget and free the channels whose destroy was refused. */
void	nvrm_chan_release_held(nvrm_client *cl);
/* Client close, after the backend client is gone: the host-side records of
 * the channels whose release was deferred. */
void	nvrm_chan_free_deferred(nvrm_client *cl);
extern uint64_t nvrm_chan_slice_ns;
/* The bounded spin a semaphore waiter makes before it sleeps: the number of
 * times it reads the value.  A test sets it to 0. */
#define NVRM_SEM_SPIN_ITERS	4096
extern uint64_t nvrm_sem_spin_iters;

/*
 * The timeout a wait takes when the caller names none (timeout_ns 0).  It is
 * NVRM_CHAN_WAIT_DEFAULT_NS (two seconds) unless a caller sets it; a test
 * may set it to something short, so that a wait that runs out of time is
 * quick to see.
 */
extern uint64_t nvrm_chan_wait_default_ns;
/* Test seam: runs between the unlock and the sleep of a waiter. */
extern void (*nvrm_chan_presleep_hook)(void);

#endif /* _NVRM_CHAN_OPS_H_ */
