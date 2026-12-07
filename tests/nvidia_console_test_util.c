/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

unsigned int failures;

void
group_ok(unsigned int before, const char *name)
{

	if (failures == before)
		printf("ok   %s\n", name);
}

/*
 * The unload gate fake: the unload can run at the instant a submission takes
 * the lock, so a submission that loses the race is refused.  The work that
 * the gate takes is queued, not run: the gate's queue never runs a task from
 * inside a task, so a task that submits work leaves it for the next drain.
 */
struct nct_gate_fake nct_gate;

static void
nct_gate_unload_now(void)
{

	vsc_gate_close(&nct_gate.gate);
	nct_gate.drained = 1;
}

static void
nct_gate_lock(void *ctx)
{

	(void)ctx;
	if (nct_gate.close_at_lock) {
		nct_gate.close_at_lock = 0;
		nct_gate_unload_now();
	}
	nct_gate.held = 1;
}

static void
nct_gate_unlock(void *ctx)
{

	(void)ctx;
	nct_gate.held = 0;
}

static void
nct_gate_enqueue(void *work)
{

	if (!nct_gate.held)
		nct_gate.enqueued_unlocked++;
	nct_gate.queued++;
	if (nct_gate.drained)
		nct_gate.queued_after_drain++;
	if (nct_gate.nwork < NCT_GATE_WORK_MAX)
		nct_gate.work[nct_gate.nwork++] = work;
}

static const struct vsc_gate_ops nct_gate_ops = {
	.lock = nct_gate_lock,
	.unlock = nct_gate_unlock,
	.enqueue = nct_gate_enqueue
};

void
nct_gate_reset(void)
{

	memset(&nct_gate, 0, sizeof(nct_gate));
	vsc_gate_init(&nct_gate.gate, &nct_gate_ops, NULL);
}

/*
 * Run the work the gate took.  The work that a run queues is left for the
 * next drain: the queue never runs a task from inside a task.
 */
void
nct_gate_drain(void)
{
	void *work[NCT_GATE_WORK_MAX];
	int count, index;

	count = nct_gate.nwork;
	if (count > NCT_GATE_WORK_MAX)
		count = NCT_GATE_WORK_MAX;
	for (index = 0; index < count; index++)
		work[index] = nct_gate.work[index];
	for (index = count; index < nct_gate.nwork; index++)
		nct_gate.work[index - count] = nct_gate.work[index];
	nct_gate.nwork -= count;
	for (index = 0; index < count; index++) {
		if (nct_gate.run != NULL)
			nct_gate.run(work[index]);
	}
}

/* The old protocol queues without asking the gate: the queue itself. */
void
nct_gate_queue(void *work)
{

	nct_gate_enqueue(work);
}
