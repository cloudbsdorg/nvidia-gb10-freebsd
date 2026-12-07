/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

static void
nvc_gate_lock_fn(void *ctx)
{

	(void)ctx;
	mtx_lock(&nvc_gate_lock);
}

static void
nvc_gate_unlock_fn(void *ctx)
{

	(void)ctx;
	mtx_unlock(&nvc_gate_lock);
}

static void
nvc_gate_enqueue(void *work)
{

	taskqueue_enqueue(taskqueue_thread, work);
}

const struct vsc_gate_ops nvc_gate_ops = {
	.lock = nvc_gate_lock_fn,
	.unlock = nvc_gate_unlock_fn,
	.enqueue = nvc_gate_enqueue
};

/* The gate takes the work: 0 when it was queued, ESHUTDOWN when it was refused. */
static int
nvc_gate_submit_work(void *ctx, void *work)
{

	return (vsc_gate_submit((struct vsc_gate *)ctx, work));
}

/*
 * The work a GPU owes.  The flags are atomic: the NVKMS callback sets them
 * without the lock the replay reads them under.
 */
static int
nvc_lost_peek(void *ctx, enum ncp_lost_kind kind)
{
	struct ncp_lost *lost = ctx;

	return (atomic_load_acq_int(&lost->flags[kind]) != 0);
}

static int
nvc_lost_take(void *ctx, enum ncp_lost_kind kind)
{
	struct ncp_lost *lost = ctx;

	return (atomic_cmpset_int(&lost->flags[kind], 1, 0));
}

static void
nvc_lost_owe(void *ctx, enum ncp_lost_kind kind)
{
	struct ncp_lost *lost = ctx;

	atomic_store_rel_int(&lost->flags[kind], 1);
}

const struct ncp_lost_ops nvc_lost_ops = {
	.peek = nvc_lost_peek,
	.take = nvc_lost_take,
	.owe = nvc_lost_owe
};

/* The words for the work a GPU owes. */
static const char *
nvc_lost_words(enum ncp_lost_kind kind)
{

	switch (kind) {
	case NCP_LOST_RESCAN:
		return ("a display rescan");
	case NCP_LOST_RECLAIM:
		return ("a reclaim");
	default:
		return ("work");
	}
}

/*
 * The work stays owed: say so, and say what clears it.  The admin whose
 * second monitor never came back reads this line, so it names the work and
 * the condition, not only the fact.
 */
static void
nvc_lost_report(struct nvc_gpu *gpu, enum ncp_lost_kind kind, const char *why)
{

	printf("nvidia_console: GPU %u still owes %s; %s\n",
	    (unsigned int)gpu->info.gpu_id, nvc_lost_words(kind), why);
}

void
nvc_enum_callback(const struct NvKmsKapiGpuInfo *info)
{

	if (info == NULL)
		return;
	if (nvc_enum.count == NV_MAX_GPUS)
		return;
	nvc_enum.info[nvc_enum.count++] = *info;
}

void
nvc_event_callback(const struct NvKmsKapiEvent *event)
{
	struct nvc_gpu *gpu;

	if (event == NULL)
		return;
	gpu = event->privateData;
	if (gpu != NULL && vsc_gate_submit(&nvc_gate, &gpu->rescan_task) != 0)
		ncp_lost_note(&gpu->lost, NCP_LOST_RESCAN);
}

void
nvc_yield(void *arg)
{
	struct nvc_gpu *gpu;

	gpu = arg;
	ncp_slots_yield(&gpu->slots);
	/* The client owns NVKMS now: this module no longer does. */
	atomic_store_rel_int(&gpu->owns, 0);
	atomic_store_rel_int(&gpu->console_owner, 0);
}

void
nvc_reclaim(void *arg)
{
	struct nvc_gpu *gpu;

	gpu = arg;
	if (vsc_gate_submit(&nvc_gate, &gpu->reclaim_task) != 0)
		ncp_lost_note(&gpu->lost, NCP_LOST_RECLAIM);
}

static void
nvc_slots_lock(void *ctx)
{

	mtx_lock(&((struct nvc_gpu *)ctx)->heads_lock);
}

static void
nvc_slots_unlock(void *ctx)
{

	mtx_unlock(&((struct nvc_gpu *)ctx)->heads_lock);
}

static void **
nvc_slots_slot(void *ctx, unsigned int index)
{

	return (&((struct nvc_gpu *)ctx)->heads[index].output);
}

static void
nvc_slots_park(void *handle)
{

	vt_share_output_park(handle);
}

static void
nvc_slots_unpark(void *handle)
{

	vt_share_output_unpark(handle);
}

static int
nvc_slots_unregister(void *handle, unsigned int index)
{
	int error;

	error = vt_share_output_unregister(handle);
	if (error != 0)
		printf("nvidia_console: unregister of head %u failed: %d; its "
		    "memory stays mapped, kldunload nvidia_console again when "
		    "the vt backend is idle\n", index, error);
	return (error);
}

const struct ncp_slot_ops nvc_slot_ops = {
	.lock = nvc_slots_lock,
	.unlock = nvc_slots_unlock,
	.slot = nvc_slots_slot,
	.park = nvc_slots_park,
	.unpark = nvc_slots_unpark,
	.unregister = nvc_slots_unregister
};

void
nvc_probe_task_fn(void *context, int pending)
{

	(void)context;
	(void)pending;
	if (vsc_gate_closed(&nvc_gate))
		return;
	sx_xlock(&nvc_lock);
	if (!vsc_gate_closed(&nvc_gate))
		nvc_probe_all();
	sx_xunlock(&nvc_lock);
}

static unsigned int
nvc_yielded(struct nvc_gpu *gpu)
{
	unsigned int yielded;

	mtx_lock(&gpu->heads_lock);
	yielded = (unsigned int)gpu->slots.yielded;
	mtx_unlock(&gpu->heads_lock);
	return (yielded);
}

void
nvc_rescan_task_fn(void *context, int pending)
{
	struct nvc_gpu *gpu;

	gpu = context;
	(void)pending;
	if (vsc_gate_closed(&nvc_gate)) {
		ncp_lost_note(&gpu->lost, NCP_LOST_RESCAN);
		nvc_lost_report(gpu, NCP_LOST_RESCAN,
		    "the unload gate is closed, so the work stays owed and is "
		    "offered again at the next refused unload");
		return;
	}
	sx_xlock(&nvc_lock);
	if (vsc_gate_closed(&nvc_gate)) {
		ncp_lost_note(&gpu->lost, NCP_LOST_RESCAN);
		nvc_lost_report(gpu, NCP_LOST_RESCAN,
		    "the unload gate closed while the rescan waited for the "
		    "lock, so the work stays owed and is offered again at the "
		    "next refused unload");
	} else {
		switch (ncp_rescan_plan(gpu->device != NULL,
		    gpu->pci_dev != NULL, nvc_yielded(gpu))) {
		case NCP_RESCAN_RESTART:
			printf("nvidia_console: rescanning GPU %u after a display event\n",
			    (unsigned int)gpu->info.gpu_id);
			if (nvc_stop_gpu(gpu) == 0)
				(void)nvc_start_gpu(gpu);
			break;
		case NCP_RESCAN_RETRY:
			(void)nvc_start_gpu(gpu);
			break;
		case NCP_RESCAN_DEFER:
			/* A client owns NVKMS: the reclaim task rescans. */
			ncp_lost_note(&gpu->lost, NCP_LOST_RESCAN);
			nvc_lost_report(gpu, NCP_LOST_RESCAN,
			    "a client owns NVKMS, so the rescan waits for the "
			    "reclaim that follows the client's release");
			break;
		case NCP_RESCAN_NONE:
			break;
		}
	}
	sx_xunlock(&nvc_lock);
}

void
nvc_reclaim_task_fn(void *context, int pending)
{
	struct nvc_gpu *gpu;
	int error;

	gpu = context;
	(void)pending;
	if (vsc_gate_closed(&nvc_gate)) {
		ncp_lost_note(&gpu->lost, NCP_LOST_RECLAIM);
		nvc_lost_report(gpu, NCP_LOST_RECLAIM,
		    "the unload gate is closed, so the work stays owed and is "
		    "offered again at the next refused unload");
		return;
	}
	sx_xlock(&nvc_lock);
	if (vsc_gate_closed(&nvc_gate)) {
		ncp_lost_note(&gpu->lost, NCP_LOST_RECLAIM);
		nvc_lost_report(gpu, NCP_LOST_RECLAIM,
		    "the unload gate closed while the reclaim waited for the "
		    "lock, so the work stays owed and is offered again at the "
		    "next refused unload");
		goto out;
	}
	if (gpu->device == NULL)
		goto out;
	if (nvc_kapi.grabOwnership(gpu->device) != NV_TRUE) {
		printf("nvidia_console: could not reclaim NVKMS ownership; "
		    "outputs remain parked; stop the other client, then reload nvidia_console\n");
		goto out;
	}
	gpu->owns = 1;
	error = nvc_modeset_commit(gpu);
	if (error != 0) {
		printf("nvidia_console: reclaim modeset failed: %d\n", error);
		nvc_kapi.releaseOwnership(gpu->device);
		gpu->owns = 0;
		goto out;
	}
	if (nvc_kapi.setConsoleOwner(gpu->device, nvc_yield, nvc_reclaim,
	    gpu) != NV_TRUE) {
		printf("nvidia_console: reclaim could not restore the console owner\n");
		nvc_kapi.releaseOwnership(gpu->device);
		gpu->owns = 0;
		goto out;
	}
	gpu->console_owner = 1;
	ncp_slots_reclaim(&gpu->slots);
	/* A display event that came while the client owned NVKMS is due now.
	 * The hand-off keeps the work owed when the gate refuses it. */
	if (ncp_lost_hand_off(&gpu->lost, NCP_LOST_RESCAN, nvc_gate_submit_work,
	    &nvc_gate, &gpu->rescan_task) == NCP_LOST_REFUSED)
		nvc_lost_report(gpu, NCP_LOST_RESCAN,
		    "the unload gate refused the rescan, so the work stays owed "
		    "and is offered again at the next refused unload");
out:
	sx_xunlock(&nvc_lock);
}

/*
 * A refused unload reopens the gate; the events and reclaims it refused are
 * replayed for every GPU that is still open (a rescan decides what is due).
 * The work that is owed is planned, not consumed: the flag is cleared only
 * when the gate takes the work.
 */
void
nvc_replay_refused(void)
{
	struct nvc_gpu *gpu;
	unsigned int index, refused;

	sx_xlock(&nvc_lock);
	/* Time: O(enumerated GPU slots). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++) {
		gpu = &nvc_gpu[index];
		refused = ncp_replay_lost(&gpu->lost, gpu->device != NULL,
		    nvc_yielded(gpu), nvc_gate_submit_work, &nvc_gate,
		    &gpu->rescan_task, &gpu->reclaim_task);
		if ((refused & NCP_REPLAY_RESCAN) != 0)
			nvc_lost_report(gpu, NCP_LOST_RESCAN,
			    "the unload gate refused the rescan, so the work "
			    "stays owed and is offered again at the next refused "
			    "unload");
		if ((refused & NCP_REPLAY_RECLAIM) != 0)
			nvc_lost_report(gpu, NCP_LOST_RECLAIM,
			    "the unload gate refused the reclaim, so the work "
			    "stays owed and is offered again at the next refused "
			    "unload");
	}
	sx_xunlock(&nvc_lock);
}

/* Waits for every queued or running task of this module. */
void
nvc_drain_tasks(void)
{
	unsigned int index;

	taskqueue_drain(taskqueue_thread, &nvc_probe_task);
	/* Time: O(enumerated GPU slots). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++) {
		taskqueue_drain(taskqueue_thread, &nvc_gpu[index].rescan_task);
		taskqueue_drain(taskqueue_thread, &nvc_gpu[index].reclaim_task);
	}
}
