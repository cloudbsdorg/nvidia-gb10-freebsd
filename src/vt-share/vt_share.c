/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

MALLOC_DEFINE(M_VT_SHARE, "vt_share", "vt console sharing");

struct vt_share_softc vs_softc;

struct mtx vs_gate_lock;	/* the unload gate's lock */

struct vsc_gate vs_gate;

void
vs_rebuild_task(void *context, int pending)
{
	struct vt_share_softc *sc;

	(void)pending;
	sc = context;
	sx_xlock(&sc->vs_lock);
	if (sc->vs_loaded)
		(void)vs_rebuild_locked(sc, &sc->vs_config, 1);
	sx_xunlock(&sc->vs_lock);
}

static int
vs_backend_release_fn(void *arg)
{

	return (vt_deallocate(&vt_share_driver, arg));
}

/*
 * The unload: refuse (EBUSY) before anything is freed, or free everything.
 * The gate closes first so no event queues work behind the drain.
 */
static int
vs_unload(struct vt_share_softc *sc)
{
	struct vt_share_live_set *oldset;
	int error;

	error = 0;
	if (KERNEL_PANICKED() || kdb_active) {
		error = EBUSY;
		return (error);
	}
	/* No event queues a rebuild from here on, then wait. */
	vsc_gate_close(&vs_gate);
	taskqueue_drain(taskqueue_thread, &sc->vs_rebuild_task);
	sx_xlock(&sc->vs_lock);
	if (sc->vs_nproviders != 0) {
		sx_xunlock(&sc->vs_lock);
		if (vsc_gate_open(&vs_gate) != 0)
			vs_schedule_rebuild();	/* replay a refusal */
		printf("vt_share: unload refused: an output provider is "
		    "still registered; unload it first (kldunload "
		    "nvidia_console), then unload vt_share\n");
		error = EBUSY;
		return (error);
	}
	/*
	 * Give the vt backend back before anything is torn down: if vt
	 * will not let go, the module stays fully loaded.
	 */
	error = vsc_backend_release(sc->vs_backend_held &&
	    main_vd->vd_driver == &vt_share_driver &&
	    main_vd->vd_softc == sc, vs_backend_release_fn, sc);
	if (error != 0) {
		sx_xunlock(&sc->vs_lock);
		(void)vsc_gate_open(&vs_gate);
		vs_schedule_rebuild();
		printf("vt_share: unload refused: vt(4) still draws through "
		    "this module (error %d); switch the console to another "
		    "backend, then unload vt_share again\n", error);
		error = EBUSY;
		return (error);
	}
	sc->vs_backend_held = 0;
	sc->vs_loaded = 0;
	/*
	 * Take the write path out before the state is freed: a sysctl
	 * write after this point finds vs_loaded clear and builds
	 * nothing; one in flight finishes before the oids are gone.
	 */
	sx_xunlock(&sc->vs_lock);
	error = sysctl_ctx_free(&sc->vs_sysctl);
	sx_xlock(&sc->vs_lock);
	if (error != 0) {
		/* The oids stay registered: the module stays loaded. */
		sc->vs_loaded = 1;
		sx_xunlock(&sc->vs_lock);
		(void)vsc_gate_open(&vs_gate);
		vs_schedule_rebuild();
		printf("vt_share: unload refused: the sysctls are in use; "
		    "try kldunload vt_share again\n");
		error = EBUSY;
		return (error);
	}
	oldset = sc->vs_live;
	atomic_store_rel_ptr((uintptr_t *)&sc->vs_live, (uintptr_t)NULL);
	epoch_wait_preempt(sc->vs_epoch);
	if (oldset != NULL)
		free(oldset, M_VT_SHARE);
	if (sc->vs_canvas.fb_vbase != 0) {
		free((void *)sc->vs_canvas.fb_vbase, M_VT_SHARE);
		sc->vs_canvas.fb_vbase = 0;
	}
	vs_unmap_firmware(sc);
	sx_xunlock(&sc->vs_lock);
	epoch_free(sc->vs_epoch);
	sx_destroy(&sc->vs_lock);
	return (error);
}

static int
vs_module_event(module_t module, int event, void *argument)
{
	struct vt_share_softc *sc;
	int error;

	(void)module;
	(void)argument;
	sc = &vs_softc;
	error = 0;
	switch (event) {
	case MOD_LOAD:
		memset(sc, 0, sizeof(*sc));
		sx_init(&sc->vs_lock, "vt_share");
		sc->vs_epoch = epoch_alloc("vt_share", EPOCH_PREEMPT);
		if (sc->vs_epoch == NULL) {
			sx_destroy(&sc->vs_lock);
			return (ENOMEM);
		}
		mtx_init(&vs_gate_lock, "vt_share gate", NULL, MTX_DEF);
		vsc_gate_init(&vs_gate, &vs_gate_ops, NULL);
		TASK_INIT(&sc->vs_rebuild_task, 0, vs_rebuild_task, sc);
		vs_load_tunables(sc);
		error = vs_sysctl_init(sc);
		if (error != 0) {
			sysctl_ctx_free(&sc->vs_sysctl);
			epoch_free(sc->vs_epoch);
			mtx_destroy(&vs_gate_lock);	/* never published */
			sx_destroy(&sc->vs_lock);
			return (error);
		}
		sc->vs_loaded = 1;
		break;
	case MOD_QUIESCE:
		if (KERNEL_PANICKED() || kdb_active) {
			error = EBUSY;
			break;
		}
		sx_xlock(&sc->vs_lock);
		if (sc->vs_nproviders != 0)
			error = EBUSY;
		sx_xunlock(&sc->vs_lock);
		break;
	case MOD_UNLOAD:
		error = vs_unload(sc);
		break;
	default:
		error = EOPNOTSUPP;
		break;
	}
	return (error);
}

static moduledata_t vt_share_mod = {
	"vt_share",
	vs_module_event,
	NULL
};

DECLARE_MODULE(vt_share, vt_share_mod, SI_SUB_DRIVERS, SI_ORDER_MIDDLE);

MODULE_VERSION(vt_share, 1);
