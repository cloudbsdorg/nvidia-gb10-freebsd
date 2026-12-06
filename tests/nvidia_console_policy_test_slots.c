/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

/*
 * The head slots, driven through an interleaving: the yield (the NVKMS
 * callback) runs in the middle of a retire, in the window where the retire
 * has the handle but has not yet freed it.  A fake handle records whether it
 * was freed, and any park or unpark of a freed handle is a violation.
 */
#define SLOT_COUNT 3

struct fake_handle {
	int freed;
	int parked;
	int unregister_fails;
};

struct fake_gpu {
	struct fake_handle *slot[SLOT_COUNT];
	struct fake_handle handles[SLOT_COUNT];
	struct ncp_slots slots;
	int lock_depth;
	int use_after_free;
	int unregistered_under_lock;
	int park_without_lock;
	int interleave_at;		/* slot index whose retire is interrupted, or -1 */
};

static struct fake_gpu fake;

static void
fake_lock(void *ctx)
{

	(void)ctx;
	fake.lock_depth++;
}

static void
fake_unlock(void *ctx)
{

	(void)ctx;
	fake.lock_depth--;
}

static void **
fake_slot(void *ctx, unsigned int index)
{

	(void)ctx;
	return ((void **)&fake.slot[index]);
}

static void
fake_park(void *handle)
{
	struct fake_handle *h = handle;

	/* The slot lock is held while park runs, as in the driver. */
	if (fake.lock_depth == 0)
		fake.park_without_lock++;
	if (h->freed)
		fake.use_after_free++;
	h->parked = 1;
}

static void
fake_unpark(void *handle)
{
	struct fake_handle *h = handle;

	if (h->freed)
		fake.use_after_free++;
	h->parked = 0;
}

static int
fake_unregister(void *handle, unsigned int index)
{
	struct fake_handle *h = handle;

	if (fake.lock_depth != 0)
		fake.unregistered_under_lock++;
	if (!h->unregister_fails)
		h->freed = 1;
	/* The NVKMS callback arrives while this handle is being retired. */
	if ((int)index == fake.interleave_at)
		ncp_slots_yield(&fake.slots);
	return (h->unregister_fails ? EBUSY : 0);
}

static const struct ncp_slot_ops fake_ops = {
	.lock = fake_lock,
	.unlock = fake_unlock,
	.slot = fake_slot,
	.park = fake_park,
	.unpark = fake_unpark,
	.unregister = fake_unregister
};

static void
fake_reset(int interleave_at)
{
	unsigned int i;

	memset(&fake, 0, sizeof(fake));
	for (i = 0; i < SLOT_COUNT; i++)
		fake.slot[i] = &fake.handles[i];
	fake.slots.ops = &fake_ops;
	fake.slots.n = SLOT_COUNT;
	fake.interleave_at = interleave_at;
}

/*
 * The control: a retire that unregisters while the handle is still in its
 * slot, as the code did before.  The harness must catch it.
 */
static void
naive_retire(struct ncp_slots *slots)
{
	void **slot;
	unsigned int i;

	for (i = 0; i < slots->n; i++) {
		slot = slots->ops->slot(slots->ctx, i);
		if (*slot == NULL)
			continue;
		(void)slots->ops->unregister(*slot, i);
		*slot = NULL;
	}
}

void
test_slots(void)
{
	unsigned int before = failures;
	unsigned int i;

	/* The control is caught: the old order lets the yield see a freed handle. */
	fake_reset(1);
	naive_retire(&fake.slots);
	CHECK(fake.use_after_free > 0,
	    "control: a retire that frees before detaching is detected");

	/* A yield in the middle of a successful retire never touches a freed handle. */
	fake_reset(1);
	CHECK(ncp_slots_retire(&fake.slots) == 0, "retire succeeds");
	CHECK(fake.use_after_free == 0, "yield in the window: no use after free");
	CHECK(fake.unregistered_under_lock == 0, "unregister runs without the lock");
	CHECK(fake.lock_depth == 0, "lock is balanced");
	for (i = 0; i < SLOT_COUNT; i++)
		CHECK(fake.slot[i] == NULL && fake.handles[i].freed == 1,
		    "every handle retired and detached");
	CHECK(fake.slots.yielded == 1, "the yield was recorded");
	CHECK(fake.handles[2].parked == 1 && fake.handles[1].parked == 0,
	    "attached handles were parked, the detached one was not");

	/* A failed unregister keeps the handle, and parks it if a yield came. */
	fake_reset(1);
	fake.handles[1].unregister_fails = 1;
	CHECK(ncp_slots_retire(&fake.slots) == EBUSY, "failed unregister is EBUSY");
	CHECK(fake.slot[1] == &fake.handles[1] && fake.handles[1].freed == 0,
	    "the failed handle stays attached and alive");
	CHECK(fake.handles[1].parked == 1, "the kept handle is parked after a yield");
	CHECK(fake.slot[0] == NULL && fake.slot[2] == NULL,
	    "the others were retired");
	CHECK(fake.use_after_free == 0 && fake.lock_depth == 0,
	    "no use after free, lock balanced");
	CHECK(fake.park_without_lock == 0, "park runs under the slot lock");

	/* Without a yield a failed unregister parks nothing. */
	fake_reset(-1);
	fake.handles[0].unregister_fails = 1;
	CHECK(ncp_slots_retire(&fake.slots) == EBUSY, "failure without a yield");
	CHECK(fake.handles[0].parked == 0, "not parked without a yield");

	/* A head attached after a yield is parked at once. */
	fake_reset(-1);
	fake.slot[0] = NULL;
	ncp_slots_yield(&fake.slots);
	ncp_slots_attach(&fake.slots, 0, &fake.handles[0]);
	CHECK(fake.slot[0] == &fake.handles[0] && fake.handles[0].parked == 1,
	    "a head attached after a yield is parked");
	fake_reset(-1);
	fake.slot[0] = NULL;
	ncp_slots_attach(&fake.slots, 0, &fake.handles[0]);
	CHECK(fake.slot[0] == &fake.handles[0] && fake.handles[0].parked == 0,
	    "a head attached with no yield stays live");
	CHECK(fake.lock_depth == 0, "lock is balanced after attach");

	/* Reclaim unparks every attached handle and clears the yield. */
	fake_reset(-1);
	ncp_slots_yield(&fake.slots);
	fake.slot[1] = NULL;
	CHECK(fake.handles[0].parked == 1 && fake.handles[2].parked == 1,
	    "yield parks the attached handles");
	ncp_slots_reclaim(&fake.slots);
	CHECK(fake.handles[0].parked == 0 && fake.handles[2].parked == 0 &&
	    fake.slots.yielded == 0, "reclaim unparks and clears the yield");
	CHECK(fake.lock_depth == 0, "lock is balanced after reclaim");
	CHECK(fake.park_without_lock == 0, "park runs under the slot lock");
	group_ok(before, "head slots against a yield in the retire window");
}

/*
 * A refused unload: the reclaim task was queued before the gate closed, the
 * drain ran it while the gate was closed (it skips itself, uncounted), then a
 * head failed to retire.  The refusal count is zero, yet the reclaim must run
 * after the gate reopens.  The control replays only when the count is not
 * zero, as the code did, and must be seen to leave the GPU parked.
 */
static void
replay_noop(void *work)
{

	(void)work;
}

static void
replay_lock(void *ctx)
{

	(void)ctx;
}

static const struct vsc_gate_ops replay_gate_ops = {
	.lock = replay_lock, .unlock = replay_lock, .enqueue = replay_noop
};

/* Returns whether the reclaim ran after the refusal. */
static int
refused_unload_run(int count_gated)
{
	struct vsc_gate gate;
	unsigned int refused, plan;
	int reclaim_ran, lost_reclaim;

	fake_reset(-1);
	vsc_gate_init(&gate, &replay_gate_ops, NULL);
	ncp_slots_yield(&fake.slots);
	vsc_gate_close(&gate);
	reclaim_ran = 0;
	lost_reclaim = 0;
	/* The queued reclaim task runs during the drain and sees the gate closed. */
	if (!vsc_gate_closed(&gate)) {
		ncp_slots_reclaim(&fake.slots);
		reclaim_ran = 1;
	} else {
		lost_reclaim = 1;	/* it notes the work it skipped */
	}
	fake.handles[0].unregister_fails = 1;
	(void)ncp_slots_retire(&fake.slots);
	refused = vsc_gate_open(&gate);
	plan = ncp_replay_plan(1, (unsigned int)fake.slots.yielded, 0,
	    lost_reclaim);
	if ((plan & NCP_REPLAY_RECLAIM) != 0 && (!count_gated || refused != 0)) {
		ncp_slots_reclaim(&fake.slots);
		reclaim_ran = 1;
	}
	return (reclaim_ran && refused == 0);
}

void
test_replay_after_refusal(void)
{
	unsigned int before;

	before = failures;
	CHECK(ncp_replay_plan(0, 1, 1, 1) == NCP_REPLAY_NONE,
	    "a closed device replays nothing");
	CHECK(ncp_replay_plan(1, 0, 0, 0) == NCP_REPLAY_NONE &&
	    ncp_replay_plan(1, 1, 0, 0) == NCP_REPLAY_NONE,
	    "a GPU that lost nothing is left alone, its heads are not restarted");
	CHECK(ncp_replay_plan(1, 0, 1, 0) == NCP_REPLAY_RESCAN,
	    "a lost display event is rescanned");
	CHECK(ncp_replay_plan(1, 1, 1, 1) == (NCP_REPLAY_RESCAN | NCP_REPLAY_RECLAIM),
	    "a lost event and reclaim on a yielded GPU are both replayed");
	CHECK(ncp_replay_plan(1, 0, 0, 1) == NCP_REPLAY_NONE,
	    "a lost reclaim is not replayed once no client holds NVKMS");
	CHECK(refused_unload_run(0) == 1 && fake.handles[0].parked == 0,
	    "work skipped while the gate was closed is replayed on a refusal");
	CHECK(refused_unload_run(1) == 0 && fake.handles[0].parked == 1,
	    "control: replaying only on a nonzero count leaves the GPU parked "
	    "(caught)");
	group_ok(before, "a refused unload replays skipped work by GPU state");
}
