/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

/*
 * The unload gate: an event that races the unload must never queue work after
 * the unload drained the queue.  The fake runs "the unload" (close, drain) at
 * the instant the event handler is about to take the lock; the control is the
 * old protocol (test a flag, then queue) and must be caught.
 */
struct gate_fake {
	struct vsc_gate gate;
	int unload_at_lock;		/* run the unload before the lock */
	int held;
	int queued;
	int drained;
	int queued_after_drain;
	int enqueued_unlocked;
};

static struct gate_fake gfake;

static void
gate_unload_now(void)
{

	vsc_gate_close(&gfake.gate);
	gfake.drained = 1;
}

static void
gate_lock(void *ctx)
{

	(void)ctx;
	if (gfake.unload_at_lock) {
		gfake.unload_at_lock = 0;
		gate_unload_now();
	}
	gfake.held = 1;
}

static void
gate_unlock(void *ctx)
{

	(void)ctx;
	gfake.held = 0;
}

static void
gate_enqueue(void *work)
{

	(void)work;
	if (!gfake.held)
		gfake.enqueued_unlocked++;
	gfake.queued++;
	if (gfake.drained)
		gfake.queued_after_drain++;
}

static const struct vsc_gate_ops gate_ops = {
	.lock = gate_lock,
	.unlock = gate_unlock,
	.enqueue = gate_enqueue
};

static void
gate_reset(void)
{

	memset(&gfake, 0, sizeof(gfake));
	vsc_gate_init(&gfake.gate, &gate_ops, NULL);
}

/* The old protocol: look at the flag, then queue, with no lock between. */
static void
gate_old_submit(void)
{
	int closed;

	closed = gfake.gate.closed;
	if (gfake.unload_at_lock) {
		gfake.unload_at_lock = 0;
		gate_unload_now();
	}
	if (!closed)
		gate_enqueue(NULL);
}

void
test_gate(void)
{
	unsigned int before;

	before = failures;
	gate_reset();
	CHECK(vsc_gate_submit(&gfake.gate, NULL) == 0 && gfake.queued == 1,
	    "an open gate queues the work");
	CHECK(gfake.enqueued_unlocked == 0 && gfake.held == 0,
	    "the work is queued under the lock and the lock is released");

	gate_reset();
	vsc_gate_close(&gfake.gate);
	CHECK(vsc_gate_submit(&gfake.gate, NULL) != 0 && gfake.queued == 0,
	    "a closed gate queues nothing");
	vsc_gate_open(&gfake.gate);
	CHECK(vsc_gate_submit(&gfake.gate, NULL) == 0 && gfake.queued == 1,
	    "a reopened gate queues again (the failed unload path)");

	/* The window: the unload runs just as the event takes the lock. */
	gate_reset();
	gfake.unload_at_lock = 1;
	CHECK(vsc_gate_submit(&gfake.gate, NULL) != 0,
	    "an event that loses the race is refused");
	CHECK(gfake.queued_after_drain == 0 && gfake.queued == 0,
	    "nothing is queued after the unload drained");

	/* Control: the old check-then-queue is caught by the same script. */
	gate_reset();
	gfake.unload_at_lock = 1;
	gate_old_submit();
	CHECK(gfake.queued_after_drain == 1,
	    "control: check-then-queue queues after the drain (caught)");
	group_ok(before, "unload gate closes the check-then-queue window");
}

/* Refusals are counted, a reopen reports them once, an unset gate refuses. */
void
test_gate_refusals(void)
{
	struct vsc_gate unset;
	unsigned int before;

	before = failures;
	gate_reset();
	vsc_gate_close(&gfake.gate);
	CHECK(vsc_gate_closed(&gfake.gate) == 1, "a closed gate reports closed");
	(void)vsc_gate_submit(&gfake.gate, NULL);
	(void)vsc_gate_submit(&gfake.gate, NULL);
	CHECK(vsc_gate_open(&gfake.gate) == 2 && gfake.queued == 0,
	    "a reopen reports the two refused submissions and queues nothing");
	CHECK(vsc_gate_open(&gfake.gate) == 0 && !vsc_gate_closed(&gfake.gate),
	    "the refusals are reported once");
	vsc_gate_close(&gfake.gate);
	gfake.gate.refused = VSC_GATE_REFUSED_MAX;
	(void)vsc_gate_submit(&gfake.gate, NULL);
	CHECK(vsc_gate_open(&gfake.gate) == VSC_GATE_REFUSED_MAX,
	    "the refusal count saturates instead of wrapping to none");
	memset(&unset, 0, sizeof(unset));
	CHECK(vsc_gate_submit(&unset, NULL) == ESHUTDOWN &&
	    vsc_gate_closed(&unset) == 1, "a gate that was never set up refuses");
	group_ok(before, "unload gate counts and replays refusals");
}

/*
 * The close takes the gate lock: with a real mutex and two threads, a close
 * that starts while a submission is queueing cannot finish until it is done.
 * The control closes without the lock and must be seen to finish early.
 */
struct gate_threads {
	struct vsc_gate gate;
	pthread_mutex_t gate_mutex;
	pthread_mutex_t hand;
	pthread_cond_t cond;
	int inside, release, closer_started, close_done, queued;
	int lockless;
};

static struct gate_threads gt;

static void
gt_lock(void *ctx)
{

	(void)ctx;
	pthread_mutex_lock(&gt.gate_mutex);
}

static void
gt_unlock(void *ctx)
{

	(void)ctx;
	pthread_mutex_unlock(&gt.gate_mutex);
}

static void
gt_enqueue(void *work)
{

	(void)work;
	pthread_mutex_lock(&gt.hand);
	gt.queued++;
	gt.inside = 1;
	pthread_cond_broadcast(&gt.cond);
	while (!gt.release)
		pthread_cond_wait(&gt.cond, &gt.hand);
	pthread_mutex_unlock(&gt.hand);
}

static const struct vsc_gate_ops gt_ops = {
	.lock = gt_lock, .unlock = gt_unlock, .enqueue = gt_enqueue
};

static void *
gt_submitter(void *arg)
{

	(void)arg;
	(void)vsc_gate_submit(&gt.gate, NULL);
	return (NULL);
}

static void *
gt_closer(void *arg)
{

	(void)arg;
	pthread_mutex_lock(&gt.hand);
	gt.closer_started = 1;
	pthread_cond_broadcast(&gt.cond);
	pthread_mutex_unlock(&gt.hand);
	if (gt.lockless)
		gt.gate.closed = 1;	/* the mutation: no lock */
	else
		vsc_gate_close(&gt.gate);
	pthread_mutex_lock(&gt.hand);
	gt.close_done = 1;
	pthread_mutex_unlock(&gt.hand);
	return (NULL);
}

/* Returns whether the close finished while the submission held the lock. */
static int
gate_threads_run(int lockless)
{
	static const struct timespec grace = { 0, 50 * 1000 * 1000 };
	pthread_t submitter, closer;
	int finished_early;

	memset(&gt, 0, sizeof(gt));
	pthread_mutex_init(&gt.gate_mutex, NULL);
	pthread_mutex_init(&gt.hand, NULL);
	pthread_cond_init(&gt.cond, NULL);
	vsc_gate_init(&gt.gate, &gt_ops, NULL);
	gt.lockless = lockless;
	pthread_create(&submitter, NULL, gt_submitter, NULL);
	pthread_mutex_lock(&gt.hand);
	while (!gt.inside)
		pthread_cond_wait(&gt.cond, &gt.hand);
	pthread_mutex_unlock(&gt.hand);
	pthread_create(&closer, NULL, gt_closer, NULL);
	pthread_mutex_lock(&gt.hand);
	while (!gt.closer_started)
		pthread_cond_wait(&gt.cond, &gt.hand);
	pthread_mutex_unlock(&gt.hand);
	nanosleep(&grace, NULL);
	pthread_mutex_lock(&gt.hand);
	finished_early = gt.close_done;
	gt.release = 1;
	pthread_cond_broadcast(&gt.cond);
	pthread_mutex_unlock(&gt.hand);
	pthread_join(submitter, NULL);
	pthread_join(closer, NULL);
	return (finished_early);
}

void
test_gate_threads(void)
{
	unsigned int before;

	before = failures;
	CHECK(gate_threads_run(0) == 0,
	    "a close waits for a submission that is queueing");
	CHECK(gt.queued == 1 && gt.gate.closed == 1 &&
	    vsc_gate_submit(&gt.gate, NULL) == ESHUTDOWN,
	    "the submission queued before the close; later ones are refused");
	CHECK(gate_threads_run(1) == 1,
	    "control: a close without the lock finishes under the submission "
	    "(caught)");
	group_ok(before, "unload gate close is serialised with a submission");
}
