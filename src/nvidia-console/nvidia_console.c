/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

#ifndef NV_VERSION_STRING
#define NV_VERSION_STRING	"580.178.04"
#endif

MALLOC_DEFINE(M_NVIDIA_CONSOLE, "nvidia_console", "NVIDIA console outputs");

struct NvKmsKapiFunctionsTable nvc_kapi;

struct nvc_gpu nvc_gpu[NV_MAX_GPUS];

struct nvc_enum_state nvc_enum;

struct sx nvc_lock;

struct mtx nvc_gate_lock;	/* the unload gate's lock */

struct vsc_gate nvc_gate;

struct task nvc_probe_task;

int nvc_lit_gpus;

static int nvc_initialized;

/*
 * nvc_unload: stop every GPU and free the provider state.  EBUSY, with the
 * module still loaded, when a head cannot be retired or turned off.  Heads
 * already retired stay retired (and the console owner cleared); the retry
 * finishes the teardown.
 */
static int
nvc_unload(void)
{
	unsigned int index;
	int error;

	error = 0;
	/* No event queues work from here on; then wait out what is queued. */
	vsc_gate_close(&nvc_gate);
	nvc_drain_tasks();
	sx_xlock(&nvc_lock);
	/* Time: O(enumerated GPU slots * heads per GPU). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++)
		if (nvc_stop_gpu(&nvc_gpu[index]) != 0)
			error = EBUSY;
	sx_xunlock(&nvc_lock);
	if (error != 0) {
		/*
		 * Work queued before the close ran while the gate was closed
		 * and skipped itself, uncounted: replay by GPU state, whatever
		 * the refusal count says.
		 */
		(void)vsc_gate_open(&nvc_gate);
		nvc_replay_refused();
		printf("nvidia_console: unload refused: a head could not be "
		    "retired or turned off; stop the client that owns NVKMS, "
		    "then kldunload nvidia_console again\n");
		return (error);
	}
	if (sysctl_ctx_free(&nvc_sysctl) != 0) {
		/* The oids stay registered: the module stays loaded. */
		(void)vsc_gate_open(&nvc_gate);
		nvc_replay_refused();
		printf("nvidia_console: unload refused: the sysctls are in use; "
		    "try kldunload nvidia_console again\n");
		return (EBUSY);
	}
	/* Time: O(enumerated GPU slots). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++)
		mtx_destroy(&nvc_gpu[index].heads_lock);
	sx_destroy(&nvc_lock);
	nvc_initialized = 0;
	return (0);
}

/* Starts the provider: the KAPI table, the locks, the tasks, the probe. */
static int
nvc_provider_start(void)
{
	unsigned int index;

	/*
	 * The KAPI table is hundreds of bytes of function pointers: it is
	 * filled straight into the module global instead of a stack frame,
	 * and the global is emptied again when the fill fails, so a refused
	 * provider never leaves a half-filled table behind.
	 */
	memset(&nvc_kapi, 0, sizeof(nvc_kapi));
	nvc_kapi.versionString = NV_VERSION_STRING NVKMS_KAPI_CBSD_LAYOUT;
	if (nvKmsKapiGetFunctionsTable(&nvc_kapi) != NV_TRUE) {
		memset(&nvc_kapi, 0, sizeof(nvc_kapi));
		printf("nvidia_console: NVKMS KAPI version mismatch: "
		    "install nvidia, nvidia-modeset and nvidia_console "
		    "from one build\n");
		return (ENOTSUP);
	}
	memset(nvc_gpu, 0, sizeof(nvc_gpu));
	nvc_lit_gpus = 0;
	sx_init(&nvc_lock, "nvidia_console");
	(void)vsc_gate_open(&nvc_gate);
	TASK_INIT(&nvc_probe_task, 0, nvc_probe_task_fn, NULL);
	/* Time: O(enumerated GPU slots). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++) {
		TASK_INIT(&nvc_gpu[index].rescan_task, 0, nvc_rescan_task_fn,
		    &nvc_gpu[index]);
		TASK_INIT(&nvc_gpu[index].reclaim_task, 0, nvc_reclaim_task_fn,
		    &nvc_gpu[index]);
		mtx_init(&nvc_gpu[index].heads_lock, "nvidia_console heads",
		    NULL, MTX_DEF);
		nvc_gpu[index].slots.ops = &nvc_slot_ops;
		nvc_gpu[index].slots.ctx = &nvc_gpu[index];
		nvc_gpu[index].slots.n = NVKMS_KAPI_MAX_HEADS;
		/* The context first, the ops last: a callback that arrives
		 * while the state is published sees the ops only when the
		 * context is there. */
		nvc_gpu[index].lost.ctx = &nvc_gpu[index].lost;
		nvc_gpu[index].lost.ops = &nvc_lost_ops;
	}
	nvc_initialized = 1;
	(void)vsc_gate_submit(&nvc_gate, &nvc_probe_task);
	return (0);
}

/*
 * The knobs are published at load whatever the enable state, so they can
 * be read when the provider is off.
 */
static int
nvc_load(void)
{
	int error;

	mtx_init(&nvc_gate_lock, "nvidia_console gate", NULL, MTX_DEF);
	vsc_gate_init(&nvc_gate, &nvc_gate_ops, NULL);
	nvc_load_tunables();
	error = vsc_version_parse(nvc_version, &nvc_version_major,
	    &nvc_version_minor, &nvc_version_patch);
	if (error != 0)
		goto fail;
	error = nvc_sysctl_init();
	if (error != 0)
		goto fail;
	if (nvc_enable == NCP_ENABLE_OFF) {
		printf("nvidia_console: disabled by hw.nvidia_console.enable\n");
		return (0);
	}
	error = nvc_provider_start();
	if (error == 0)
		return (0);
	sysctl_ctx_free(&nvc_sysctl);
fail:
	mtx_destroy(&nvc_gate_lock);	/* never published: no producer */
	return (error);
}

static int
nvc_unload_event(void)
{

	if (KERNEL_PANICKED() || kdb_active)
		return (EBUSY);
	if (nvc_initialized)
		return (nvc_unload());
	sysctl_ctx_free(&nvc_sysctl);
	return (0);
}

static int
nvc_module_event(module_t module, int event, void *argument)
{
	int error;

	(void)module;
	(void)argument;
	error = 0;
	switch (event) {
	case MOD_LOAD:
		error = nvc_load();
		break;
	case MOD_QUIESCE:
		if (KERNEL_PANICKED() || kdb_active)
			error = EBUSY;
		break;
	case MOD_UNLOAD:
		error = nvc_unload_event();
		break;
	default:
		error = EOPNOTSUPP;
		break;
	}
	return (error);
}

static moduledata_t nvidia_console_mod = {
	"nvidia_console",
	nvc_module_event,
	NULL
};

DECLARE_MODULE(nvidia_console, nvidia_console_mod, SI_SUB_DRIVERS,
    SI_ORDER_MIDDLE);

MODULE_VERSION(nvidia_console, 1);
MODULE_DEPEND(nvidia_console, nvidia_modeset, 6, 6, 6);
MODULE_DEPEND(nvidia_console, vt_share, 1, 1, 1);
