/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

/*
 * The work a GPU owes.  A display event that came while a client owned
 * NVKMS is owed, and the reclaim hands it to the gate.  The unload closes
 * the gate as the submission takes the lock: the submit is refused, so the
 * work is still owed, and the refused unload replays it.  The old order
 * cleared the flag before the submit, so the replay had nothing to replay
 * and the heads were never restarted.
 *
 * The fake applies the production policy (ncp_rescan_plan) and the
 * production hand-off (ncp_lost_hand_off), so the deferral while a client
 * owns NVKMS is modelled, not assumed, and the reclaim-to-rescan step is
 * the one the module runs.
 */
struct lost_fake;

/* The work the gate queues: the task, and the GPU it belongs to. */
struct lost_work {
	enum ncp_lost_kind kind;
	struct lost_fake *fake;
};

struct lost_fake {
	struct ncp_lost lost;
	int have_device;
	int have_pci;
	int yielded;		/* a client owns NVKMS */
	int rescans;		/* the rescan task ran */
	int restarts;		/* the plan restarted the heads */
	int reclaims;		/* the reclaim task ran */
	int hand_off;		/* what the reclaim's hand-off reported */
	int old_order;		/* the reclaim clears the flag and ignores the submit */
	int calls;		/* the ops were called */
	struct lost_work rescan;	/* the work the rescan task is */
	struct lost_work reclaim;	/* the work the reclaim task is */
};

static int lost_submit(void *ctx, void *work);

static int
lost_peek(void *ctx, enum ncp_lost_kind kind)
{
	struct lost_fake *fake = ctx;

	fake->calls++;
	if (!ncp_lost_kind_valid(kind))
		return (0);
	return (fake->lost.flags[kind]);
}

static int
lost_take(void *ctx, enum ncp_lost_kind kind)
{
	struct lost_fake *fake = ctx;

	fake->calls++;
	if (!ncp_lost_kind_valid(kind))
		return (0);
	if (!fake->lost.flags[kind])
		return (0);
	fake->lost.flags[kind] = 0;
	return (1);
}

static void
lost_owe(void *ctx, enum ncp_lost_kind kind)
{
	struct lost_fake *fake = ctx;

	fake->calls++;
	if (!ncp_lost_kind_valid(kind))
		return;
	fake->lost.flags[kind] = 1;
}

static const struct ncp_lost_ops lost_ops = {
	.peek = lost_peek,
	.take = lost_take,
	.owe = lost_owe
};

/* The task the gate queues runs the production policy. */
static void
lost_run(void *work)
{
	struct lost_work *task = work;
	struct lost_fake *fake = task->fake;

	switch (task->kind) {
	case NCP_LOST_RESCAN:
		fake->rescans++;
		switch (ncp_rescan_plan(fake->have_device, fake->have_pci,
		    (unsigned int)fake->yielded)) {
		case NCP_RESCAN_RESTART:
			fake->restarts++;
			break;
		case NCP_RESCAN_RETRY:
			break;
		case NCP_RESCAN_DEFER:
			/* A client owns NVKMS: the rescan stays owed. */
			ncp_lost_note(&fake->lost, NCP_LOST_RESCAN);
			break;
		case NCP_RESCAN_NONE:
			break;
		}
		break;
	case NCP_LOST_RECLAIM:
		fake->reclaims++;
		/* The client released NVKMS: the outputs come back. */
		fake->yielded = 0;
		/* A display event that came while the client owned NVKMS is
		 * due now: the reclaim hands it to the gate, the way the
		 * module does. */
		if (fake->old_order) {
			/* The old order: the flag is cleared and the submit is
			 * not read, so a refused submit drops the work. */
			if (lost_take(&fake->lost, NCP_LOST_RESCAN))
				fake->hand_off = lost_submit(NULL,
				    &fake->rescan) == 0 ? NCP_LOST_HANDED_OFF :
				    NCP_LOST_REFUSED;
		} else {
			fake->hand_off = ncp_lost_hand_off(&fake->lost,
			    NCP_LOST_RESCAN, lost_submit, NULL, &fake->rescan);
		}
		break;
	default:
		/* The count is not a kind: no task runs for it. */
		break;
	}
}

/* The gate takes the work: 0 when it was queued, ESHUTDOWN when it refused. */
static int
lost_submit(void *ctx, void *work)
{

	(void)ctx;
	return (vsc_gate_submit(&nct_gate.gate, work));
}

/* What the refusal left behind. */
struct lost_result {
	int hand_off;		/* what the hand-off reported */
	int owed_after_refusal;	/* the work was still owed after the refusal */
	int refused;		/* the plan bits the gate refused */
	int rescans;
	int restarts;
	int reclaims;
	int deferred_rescans;	/* the rescans that ran while a client owned NVKMS */
	int deferred_restarts;	/* the heads restarted while a client owned NVKMS */
};

/* A GPU with one display, and a client that owns NVKMS. */
static void
lost_fake_init(struct lost_fake *fake)
{

	memset(fake, 0, sizeof(*fake));
	fake->lost.ops = &lost_ops;
	fake->lost.ctx = fake;
	fake->have_device = 1;
	fake->have_pci = 1;
	fake->yielded = 1;
	fake->rescan.kind = NCP_LOST_RESCAN;
	fake->rescan.fake = fake;
	fake->reclaim.kind = NCP_LOST_RECLAIM;
	fake->reclaim.fake = fake;
	nct_gate_reset();
	nct_gate.run = lost_run;
}

/* Run the work the gate took, until nothing is waiting. */
static void
lost_drain(void)
{

	while (nct_gate.nwork > 0)
		nct_gate_drain();
}

/*
 * The whole refusal: a display event is owed, the client releases NVKMS and
 * the reclaim hands the owed rescan to the gate as the unload closes it (the
 * submit is refused), the unload is refused too (the gate reopens) and the
 * work is replayed.  The control is the old order: the flag is cleared and
 * the submit is not read, so the work is lost and the heads are never
 * restarted.
 */
static void
lost_refused_unload_run(int old_order, struct lost_result *out)
{
	struct lost_fake fake;

	memset(out, 0, sizeof(*out));
	lost_fake_init(&fake);
	fake.old_order = old_order;

	/* A display event came while the client owned NVKMS: it is owed. */
	ncp_lost_note(&fake.lost, NCP_LOST_RESCAN);

	/* The client releases NVKMS and the reclaim task runs; the unload
	 * closes the gate as the reclaim hands the owed rescan to it, so the
	 * submit is refused. */
	fake.yielded = 0;
	(void)vsc_gate_submit(&nct_gate.gate, &fake.reclaim);
	nct_gate.close_at_lock = 1;
	lost_drain();
	out->hand_off = fake.hand_off;
	out->owed_after_refusal = ncp_lost_owed(&fake.lost, NCP_LOST_RESCAN);

	/* The unload is refused: the gate reopens and the work is replayed. */
	(void)vsc_gate_open(&nct_gate.gate);
	out->refused = ncp_replay_lost(&fake.lost, fake.have_device,
	    (unsigned int)fake.yielded, lost_submit, NULL, &fake.rescan,
	    &fake.reclaim);
	lost_drain();

	out->rescans = fake.rescans;
	out->restarts = fake.restarts;
	out->reclaims = fake.reclaims;
}

/*
 * The replay while a client still owns NVKMS: the rescan task defers it (the
 * production policy) and the work stays owed, and the heads are restarted
 * when the client releases NVKMS and the reclaim hands the rescan to the
 * gate.
 */
static void
lost_deferred_replay_run(struct lost_result *out)
{
	struct lost_fake fake;

	memset(out, 0, sizeof(*out));
	lost_fake_init(&fake);

	/* A display event came while the client owned NVKMS: it is owed. */
	ncp_lost_note(&fake.lost, NCP_LOST_RESCAN);

	/* The unload is refused while the client still owns NVKMS: the replay
	 * hands the owed rescan to the gate, and the rescan task defers it. */
	out->refused = ncp_replay_lost(&fake.lost, fake.have_device,
	    (unsigned int)fake.yielded, lost_submit, NULL, &fake.rescan,
	    &fake.reclaim);
	lost_drain();
	out->deferred_rescans = fake.rescans;
	out->deferred_restarts = fake.restarts;
	out->owed_after_refusal = ncp_lost_owed(&fake.lost, NCP_LOST_RESCAN);

	/* The client releases NVKMS: the reclaim hands the owed rescan to the
	 * gate, and the rescan restarts the heads. */
	fake.yielded = 0;
	(void)vsc_gate_submit(&nct_gate.gate, &fake.reclaim);
	lost_drain();
	out->hand_off = fake.hand_off;
	out->rescans = fake.rescans;
	out->restarts = fake.restarts;
}

/* The work the gate takes is not owed any more, and is not run twice. */
static void
lost_handed_off(void)
{
	struct lost_fake fake;

	lost_fake_init(&fake);
	fake.yielded = 0;

	ncp_lost_note(&fake.lost, NCP_LOST_RESCAN);
	CHECK(ncp_lost_hand_off(&fake.lost, NCP_LOST_RESCAN, lost_submit, NULL,
	    &fake.rescan) == NCP_LOST_HANDED_OFF, "an open gate takes the work");
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_RESCAN) == 0,
	    "the work is not owed once the gate took it");
	lost_drain();
	CHECK(fake.rescans == 1 && fake.restarts == 1, "the rescan ran");
	CHECK(ncp_lost_hand_off(&fake.lost, NCP_LOST_RESCAN, lost_submit, NULL,
	    &fake.rescan) == NCP_LOST_NOT_OWED, "nothing is owed the second time");
	lost_drain();
	CHECK(fake.rescans == 1, "the rescan did not run twice");
}

/*
 * The queue never runs a task from inside a task: the work the reclaim
 * queues waits for the next drain, the way the module's taskqueue does.
 */
static void
lost_queue(void)
{
	struct lost_fake fake;

	lost_fake_init(&fake);
	fake.yielded = 0;

	ncp_lost_note(&fake.lost, NCP_LOST_RESCAN);
	(void)vsc_gate_submit(&nct_gate.gate, &fake.reclaim);
	nct_gate_drain();
	CHECK(fake.reclaims == 1, "the reclaim ran");
	CHECK(fake.rescans == 0,
	    "the work the reclaim queued does not run inside the reclaim");
	CHECK(nct_gate.nwork == 1, "the queued work waits for the next drain");
	lost_drain();
	CHECK(fake.rescans == 1 && fake.restarts == 1,
	    "the queued work runs at the next drain");
}

/*
 * A lost reclaim on a GPU that no client holds is not replayed now, and it
 * stays owed: the plan does not consume the flag.  The control is the old
 * plan, which consumed the flag as its input and dropped the work.
 */
static void
lost_reclaim(void)
{
	struct lost_fake fake;
	unsigned int refused;

	lost_fake_init(&fake);
	fake.yielded = 0;

	ncp_lost_note(&fake.lost, NCP_LOST_RECLAIM);
	refused = ncp_replay_lost(&fake.lost, fake.have_device,
	    (unsigned int)fake.yielded, lost_submit, NULL, &fake.rescan,
	    &fake.reclaim);
	lost_drain();
	CHECK(refused == 0 && fake.reclaims == 0,
	    "a lost reclaim is not replayed while no client holds NVKMS");
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_RECLAIM) == 1,
	    "the lost reclaim is still owed");
	refused = ncp_replay_lost(&fake.lost, fake.have_device, 1, lost_submit,
	    NULL, &fake.rescan, &fake.reclaim);
	lost_drain();
	CHECK(refused == 0 && fake.reclaims == 1,
	    "the lost reclaim is replayed once a client holds NVKMS");
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_RECLAIM) == 0,
	    "the replayed reclaim is not owed any more");

	/* The control: the old plan consumed the flag and dropped the work. */
	ncp_lost_note(&fake.lost, NCP_LOST_RECLAIM);
	(void)lost_take(&fake.lost, NCP_LOST_RECLAIM);
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_RECLAIM) == 0,
	    "control: the old plan consumes the flag and drops the work "
	    "(caught)");
}

/*
 * A work that was never set up (the provider did not start) owes nothing,
 * and a kind that is not one of them never reaches the flags.
 */
static void
lost_unset(void)
{
	struct ncp_lost lost;
	struct lost_fake fake;
	struct lost_work rescan;

	memset(&lost, 0, sizeof(lost));
	memset(&rescan, 0, sizeof(rescan));
	CHECK(ncp_lost_owed(&lost, NCP_LOST_RESCAN) == 0,
	    "a work that was never set up owes nothing");
	ncp_lost_note(&lost, NCP_LOST_RESCAN);
	CHECK(ncp_lost_owed(&lost, NCP_LOST_RESCAN) == 0,
	    "noting a work that was never set up is harmless");
	CHECK(ncp_lost_hand_off(&lost, NCP_LOST_RESCAN, lost_submit, NULL,
	    &rescan) == NCP_LOST_NOT_OWED,
	    "a hand-off of a work that was never set up does nothing");

	/* The ops without their context: the state is not ready, so nothing
	 * is owed and nothing faults. */
	lost_fake_init(&fake);
	fake.lost.ctx = NULL;
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_RESCAN) == 0,
	    "a work without its context owes nothing");
	ncp_lost_note(&fake.lost, NCP_LOST_RESCAN);
	CHECK(fake.calls == 0,
	    "a work without its context never reaches the flags");
	CHECK(ncp_lost_hand_off(&fake.lost, NCP_LOST_RESCAN, lost_submit, NULL,
	    &fake.rescan) == NCP_LOST_NOT_OWED,
	    "a hand-off of a work without its context does nothing");

	/* A kind that is not one of them: the flags are never addressed. */
	lost_fake_init(&fake);
	CHECK(ncp_lost_owed(&fake.lost, NCP_LOST_KINDS) == 0,
	    "a kind that is not one of them owes nothing");
	ncp_lost_note(&fake.lost, NCP_LOST_KINDS);
	CHECK(ncp_lost_hand_off(&fake.lost, NCP_LOST_KINDS, lost_submit, NULL,
	    &fake.rescan) == NCP_LOST_NOT_OWED,
	    "a hand-off of a kind that is not one of them does nothing");
	CHECK(fake.calls == 0,
	    "a kind that is not one of them never reaches the flags");
}

void
test_lost_work(void)
{
	struct lost_result result, control, deferred;
	unsigned int before;

	before = failures;
	lost_refused_unload_run(0, &result);
	CHECK(result.hand_off == NCP_LOST_REFUSED,
	    "the refused hand-off is reported");
	CHECK(result.owed_after_refusal == 1,
	    "a refused submit leaves the work owed");
	CHECK(result.refused == 0,
	    "the replay hands the owed work to the reopened gate");
	CHECK(result.rescans == 1 && result.restarts == 1,
	    "the replay rescans and restarts the heads");
	CHECK(result.reclaims == 1, "the reclaim ran before the hand-off");

	/* The control: the old order loses the work, and the harness sees it. */
	lost_refused_unload_run(1, &control);
	CHECK(control.owed_after_refusal == 0,
	    "control: the old order drops the work (caught)");
	CHECK(control.rescans == 0 && control.restarts == 0,
	    "control: the old order never restarts the heads (caught)");

	/* A replay while a client owns NVKMS defers the rescan, and the work
	 * stays owed until the client releases NVKMS. */
	lost_deferred_replay_run(&deferred);
	CHECK(deferred.deferred_rescans == 1 && deferred.deferred_restarts == 0,
	    "a rescan is deferred while a client owns NVKMS");
	CHECK(deferred.owed_after_refusal == 1,
	    "the deferred rescan is still owed");
	CHECK(deferred.hand_off == NCP_LOST_HANDED_OFF && deferred.restarts == 1,
	    "the reclaim hands the owed rescan to the gate and the heads are "
	    "restarted");

	lost_handed_off();
	lost_queue();
	lost_reclaim();
	lost_unset();
	group_ok(before, "the owed work survives a refused submit");
}
