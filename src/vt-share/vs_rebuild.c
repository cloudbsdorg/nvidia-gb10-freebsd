/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

/* The working state of one rebuild of the output set. */
struct vs_rebuild {
	struct vsc_output *outputs;	/* working copy of vs_core, or NULL */
	u_int n;			/* outputs in the copy */
	uint32_t cw, ch;		/* the canvas the policy chose */
	uint64_t notify_enter;		/* outputs that stop being parked */
	uint64_t notify_leave;		/* outputs that become parked */
	struct fb_info new_canvas;	/* the canvas to swap in, if it changed */
	struct vt_share_live_set *newset;
	int canvas_changed;
};

/* Copies the outputs and records what changed since the last rebuild. */
static void
vs_rebuild_snapshot(struct vt_share_softc *sc, struct vs_rebuild *rb)
{
	u_int i;

	if (rb->n == 0)
		return;
	rb->outputs = malloc(sizeof(*rb->outputs) * rb->n, M_VT_SHARE,
	    M_WAITOK | M_ZERO);
	memcpy(rb->outputs, sc->vs_core, sizeof(*rb->outputs) * rb->n);
	if (sc->vs_firmware_active && sc->vs_firmware_retired) {
		rb->outputs[0].retired = 1;
		strlcpy(rb->outputs[0].reason, VS_FIRMWARE_RETIRED_REASON,
		    sizeof(rb->outputs[0].reason));
	}
	/* Time: O(outputs). Space: O(1). */
	for (i = 0; i < rb->n; i++) {
		rb->outputs[i].parked = atomic_load_acq_int(
		    &sc->vs_handles[i]->parked) != 0;
		if (sc->vs_handles[i]->provider &&
		    sc->vs_core[i].parked != rb->outputs[i].parked) {
			if (rb->outputs[i].parked)
				rb->notify_leave |= (uint64_t)1 << i;
			else
				rb->notify_enter |= (uint64_t)1 << i;
		}
		if (sc->vs_firmware_active && sc->vs_core[0].dev_key != NULL)
			rb->outputs[i].firmware_gpu = rb->outputs[i].dev_key ==
			    sc->vs_core[0].dev_key;
		else if (!sc->vs_gop_present && !rb->outputs[i].firmware)
			rb->outputs[i].firmware_gpu = vga_pci_is_boot_display(
			    sc->vs_handles[i]->dev) != 0;
	}
}

/* Applies the configuration: which outputs draw, where, on what canvas. */
static void
vs_rebuild_policy(struct vt_share_softc *sc, const struct vsc_config *config,
    struct vs_rebuild *rb)
{
	struct vsc_output *firmware;

	vsc_select(config, rb->outputs, rb->n);
	firmware = rb->outputs;
	if (sc->vs_firmware_active && firmware->retired) {
		sc->vs_firmware_retired = 1;
		firmware->selected = 0;
		firmware->primary = 0;
		strlcpy(firmware->reason, VS_FIRMWARE_RETIRED_REASON,
		    sizeof(firmware->reason));
	}
	vsc_layout(config, rb->outputs, rb->n, &rb->cw, &rb->ch,
	    VSC_CANVAS_MAX_WIDTH, VSC_CANVAS_MAX_HEIGHT);
	if (sc->vs_firmware_active && sc->vs_firmware_retired)
		strlcpy(firmware->state, VSC_STATE_RETIRED,
		    sizeof(firmware->state));
}

static void
vs_rebuild_discard(struct vs_rebuild *rb)
{

	free(rb->newset, M_VT_SHARE);
	rb->newset = NULL;
	if (rb->new_canvas.fb_vbase != 0)
		free((void *)rb->new_canvas.fb_vbase, M_VT_SHARE);
	memset(&rb->new_canvas, 0, sizeof(rb->new_canvas));
	free(rb->outputs, M_VT_SHARE);
	rb->outputs = NULL;
}

/* Builds the canvas (when it changed) and the live set to swap in. */
static int
vs_rebuild_prepare(struct vt_share_softc *sc, struct vs_rebuild *rb)
{
	u_int i, live;
	int error;

	memset(&rb->new_canvas, 0, sizeof(rb->new_canvas));
	rb->canvas_changed = rb->cw != sc->vs_cw || rb->ch != sc->vs_ch ||
	    (rb->cw != 0 && sc->vs_canvas.fb_vbase == 0);
	if (rb->canvas_changed && rb->cw != 0) {
		error = vs_canvas_allocate(&rb->new_canvas, rb->cw, rb->ch);
		if (error != 0)
			return (error);
	}
	live = 0;
	/* Time: O(outputs). Space: O(1). */
	for (i = 0; i < rb->n; i++) {
		if (strcmp(rb->outputs[i].state, VSC_STATE_LIVE) == 0)
			live++;
	}
	rb->newset = malloc(sizeof(*rb->newset) +
	    sizeof(rb->newset->entries[0]) * live, M_VT_SHARE,
	    M_WAITOK | M_ZERO);
	rb->newset->cw = rb->cw;
	rb->newset->ch = rb->ch;
	rb->newset->canvas = (const uint32_t *)(rb->canvas_changed ?
	    rb->new_canvas.fb_vbase : sc->vs_canvas.fb_vbase);
	rb->newset->count = live;
	live = 0;
	for (i = 0; i < rb->n; i++) {
		if (strcmp(rb->outputs[i].state, VSC_STATE_LIVE) != 0)
			continue;
		rb->newset->entries[live].core = rb->outputs[i];
		rb->newset->entries[live].output = sc->vs_handles[i];
		live++;
	}
	return (0);
}

/* Publishes the prepared state and frees what it replaced. */
static int
vs_rebuild_swap(struct vt_share_softc *sc, const struct vsc_config *config,
    struct vs_rebuild *rb)
{
	struct vt_share_live_set *oldset;
	struct fb_info old_canvas;
	int error;

	if (sc->vs_backend_held && (rb->canvas_changed || sc->vs_nproviders == 0)) {
		error = vt_deallocate(&vt_share_driver, sc);
		if (error != 0)
			return (error);
		sc->vs_backend_held = 0;
	}
	memset(&old_canvas, 0, sizeof(old_canvas));
	if (rb->canvas_changed) {
		old_canvas = sc->vs_canvas;
		sc->vs_canvas = rb->new_canvas;
		memset(&rb->new_canvas, 0, sizeof(rb->new_canvas));
	}
	if (rb->n != 0)
		memcpy(sc->vs_core, rb->outputs, sizeof(*rb->outputs) * rb->n);
	sc->vs_cw = rb->cw;
	sc->vs_ch = rb->ch;
	if (config != &sc->vs_config)
		sc->vs_config = *config;
	oldset = sc->vs_live;
	atomic_store_rel_ptr((uintptr_t *)&sc->vs_live, (uintptr_t)rb->newset);
	rb->newset = NULL;
	epoch_wait_preempt(sc->vs_epoch);
	if (oldset != NULL)
		free(oldset, M_VT_SHARE);
	if (old_canvas.fb_vbase != 0)
		free((void *)old_canvas.fb_vbase, M_VT_SHARE);
	return (0);
}

/* Takes the vt backend when there is something to show, then redraws. */
static void
vs_rebuild_backend(struct vt_share_softc *sc, const struct vs_rebuild *rb,
    int redraw)
{
	int error;

	if (!sc->vs_backend_held && sc->vs_nproviders != 0 && rb->cw != 0 &&
	    rb->ch != 0) {
		error = vt_allocate(&vt_share_driver, sc);
		if (error == 0) {
			sc->vs_backend_held = 1;
			sc->vs_busy_logged = 0;
		} else if (error == EEXIST) {
			if (!sc->vs_busy_logged) {
				printf("vt_share: vt backend busy with %s; outputs kept, "
				    "not shown until it is replaced (see vt_share(4))\n",
				    main_vd->vd_driver == NULL ? "unknown" :
				    main_vd->vd_driver->vd_name);
				sc->vs_busy_logged = 1;
			}
		} else {
			printf("vt_share: could not take vt backend: %d\n", error);
		}
	}
	if (sc->vs_backend_held && (redraw || rb->canvas_changed))
		vs_blit_all(sc, 1, sc->vs_canvas.fb_cmap[TC_BLACK], 0);
}

/* Tells each provider whose output was parked or unparked. */
static void
vs_rebuild_notify(struct vt_share_softc *sc, const struct vs_rebuild *rb)
{
	u_int i;

	/* Time: O(outputs). Space: O(1). */
	for (i = 0; i < rb->n; i++) {
		if ((rb->notify_leave & ((uint64_t)1 << i)) != 0)
			sc->vs_handles[i]->ops.vso_leave(sc->vs_handles[i]->softc);
		else if ((rb->notify_enter & ((uint64_t)1 << i)) != 0)
			sc->vs_handles[i]->ops.vso_enter(sc->vs_handles[i]->softc);
	}
}

int
vs_rebuild_locked(struct vt_share_softc *sc, const struct vsc_config *config,
    int redraw)
{
	struct vs_rebuild rb;
	int error, saved_firmware_retired;

	memset(&rb, 0, sizeof(rb));
	rb.n = sc->vs_noutputs;
	saved_firmware_retired = sc->vs_firmware_retired;
	sc->vs_backend_held = main_vd->vd_driver == &vt_share_driver &&
	    main_vd->vd_softc == sc;
	vs_rebuild_snapshot(sc, &rb);
	vs_rebuild_policy(sc, config, &rb);
	error = vs_rebuild_prepare(sc, &rb);
	if (error == 0)
		error = vs_rebuild_swap(sc, config, &rb);
	if (error != 0) {
		sc->vs_firmware_retired = saved_firmware_retired;
		vs_rebuild_discard(&rb);
		return (error);
	}
	free(rb.outputs, M_VT_SHARE);
	rb.outputs = NULL;
	vs_rebuild_backend(sc, &rb, redraw);
	vs_rebuild_notify(sc, &rb);
	return (0);
}
