/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

int
vs_channel_valid(uint32_t offset, uint32_t length, uint32_t bpp)
{

	return (length != 0 && length <= VSC_BYTE_BITS && offset < bpp &&
	    length <= bpp - offset);
}

int
vs_bpp_valid(uint32_t bpp)
{

	return (bpp == VSC_BPP_RGB16 || bpp == VSC_BPP_RGB24 ||
	    bpp == VSC_BPP_XRGB32);
}

int
vs_make_id(device_t dev, const char *connector, char *id, size_t size)
{
	int length;

	length = snprintf(id, size, "pci%u:%u:%u:%u/%s",
	    (unsigned int)pci_get_domain(dev), (unsigned int)pci_get_bus(dev),
	    (unsigned int)pci_get_slot(dev), (unsigned int)pci_get_function(dev),
	    connector);
	if (length < 0 || (size_t)length >= size || !vsc_id_valid(id))
		return (EINVAL);
	return (0);
}

/* A string field must be set and fit its destination with its terminator. */
static int
vs_string_fits(const char *text, size_t size)
{
	size_t length;

	length = strnlen(text, size);
	return (length != 0 && length < size);
}

/* The pointers, the ABI number and the names of a descriptor. */
static int
vs_desc_names_valid(const struct vt_share_output_desc *desc,
    const struct vt_share_output_ops *ops)
{

	if (desc == NULL || ops == NULL || ops->vso_enter == NULL ||
	    ops->vso_leave == NULL || desc->vso_provider == NULL ||
	    desc->vso_dev == NULL || desc->vso_connector == NULL ||
	    desc->vso_vbase == 0 || desc->vso_memattr == NULL)
		return (0);
	return (desc->vso_abi == VT_SHARE_ABI_VERSION &&
	    vsc_connector_name_valid(desc->vso_connector) &&
	    vs_string_fits(desc->vso_provider,
	    sizeof(((struct vsc_output *)0)->provider)) &&
	    vs_string_fits(desc->vso_memattr,
	    sizeof(((struct vsc_output *)0)->memattr)));
}

/* The size, stride and pixel layout of a descriptor. */
static int
vs_desc_geometry_valid(const struct vt_share_output_desc *desc)
{
	uint64_t minimum_stride, mapping_size;

	if (desc->vso_width == 0 || desc->vso_height == 0 ||
	    desc->vso_width > INT_MAX || desc->vso_height > INT_MAX ||
	    desc->vso_stride > INT_MAX || !vs_bpp_valid(desc->vso_bpp))
		return (0);
	minimum_stride = (uint64_t)desc->vso_width * (desc->vso_bpp / NBBY);
	if (desc->vso_stride < minimum_stride)
		return (0);
	mapping_size = (uint64_t)desc->vso_height * desc->vso_stride;
	if (mapping_size > INT_MAX)
		return (0);
	if (vsc_fb_alignment(desc->vso_vbase, desc->vso_stride,
	    desc->vso_bpp) != 0)
		return (0);
	return (vs_channel_valid(desc->vso_roff, desc->vso_rlen, desc->vso_bpp) &&
	    vs_channel_valid(desc->vso_goff, desc->vso_glen, desc->vso_bpp) &&
	    vs_channel_valid(desc->vso_boff, desc->vso_blen, desc->vso_bpp));
}

static int
vs_validate_desc(const struct vt_share_output_desc *desc,
    const struct vt_share_output_ops *ops, struct vt_share_output **result)
{

	if (result == NULL)
		return (EINVAL);
	*result = NULL;
	if (!vs_desc_names_valid(desc, ops) || !vs_desc_geometry_valid(desc))
		return (EINVAL);
	return (0);
}

void
vs_absent_cb(const char *id)
{
	struct vt_share_softc *sc;

	sc = &vs_softc;
	if (sc->vs_nabsent < VSC_MAX_OUTPUTS)
		sc->vs_absent[sc->vs_nabsent++] = id;
}

int
vt_share_output_register(const struct vt_share_output_desc *desc,
    const struct vt_share_output_ops *ops, void *softc,
    struct vt_share_output **result)
{
	struct vt_share_softc *sc;
	struct vt_share_output *output;
	struct vsc_output core;
	char id[VSC_ID_MAX];
	u_int index;
	int error, first, firmware_was_active;

	first = 0;
	firmware_was_active = 0;
	error = vs_validate_desc(desc, ops, result);
	if (error != 0)
		return (error);
	error = vs_make_id(desc->vso_dev, desc->vso_connector, id, sizeof(id));
	if (error != 0)
		return (error);
	output = malloc(sizeof(*output), M_VT_SHARE, M_WAITOK | M_ZERO);
	output->ops = *ops;
	output->softc = softc;
	output->dev = desc->vso_dev;
	output->vbase = desc->vso_vbase;
	output->provider = 1;
	memset(&core, 0, sizeof(core));
	strlcpy(core.id, id, sizeof(core.id));
	strlcpy(core.provider, desc->vso_provider, sizeof(core.provider));
	core.registered = 1;
	core.width = desc->vso_width;
	core.height = desc->vso_height;
	core.bpp = desc->vso_bpp;
	core.stride = desc->vso_stride;
	core.roff = desc->vso_roff;
	core.goff = desc->vso_goff;
	core.boff = desc->vso_boff;
	core.rlen = desc->vso_rlen;
	core.glen = desc->vso_glen;
	core.blen = desc->vso_blen;
	core.dev_key = desc->vso_dev;
	core.connector_order = desc->vso_connector_order;
	strlcpy(core.memattr, desc->vso_memattr, sizeof(core.memattr));

	sc = &vs_softc;
	sx_xlock(&sc->vs_lock);
	if (!sc->vs_loaded) {
		error = ENXIO;
		goto fail;
	}
	first = sc->vs_nproviders == 0;
	firmware_was_active = sc->vs_firmware_active;
	if (first) {
		error = vs_add_firmware(sc);
		if (error != 0)
			printf("vt_share: firmware output unavailable: %d\n", error);
	}
	/* Time: O(registered outputs). Space: O(1). */
	for (index = 0; index < sc->vs_noutputs; index++) {
		if (sc->vs_core[index].registered &&
		    strcmp(sc->vs_core[index].id, id) == 0) {
			error = EEXIST;
			goto fail;
		}
	}
	if (sc->vs_nproviders >= VSC_MAX_OUTPUTS ||
	    sc->vs_noutputs >= VS_MAX_OUTPUTS) {
		error = ENOSPC;
		goto fail;
	}
	index = sc->vs_noutputs;
	sc->vs_handles[index] = output;
	sc->vs_core[index] = core;
	sc->vs_noutputs++;
	sc->vs_nproviders++;
	error = vs_rebuild_locked(sc, &sc->vs_config, 1);
	if (error != 0) {
		sc->vs_nproviders--;
		sc->vs_noutputs--;
		sc->vs_handles[index] = NULL;
		memset(&sc->vs_core[index], 0, sizeof(sc->vs_core[index]));
		goto fail;
	}
	sx_xunlock(&sc->vs_lock);
	*result = output;
	return (0);
fail:
	if (first && !firmware_was_active && sc->vs_nproviders == 0)
		vs_forget_firmware(sc);
	sx_xunlock(&sc->vs_lock);
	free(output, M_VT_SHARE);
	return (error);
}

int
vt_share_firmware_live(device_t dev)
{
	struct vt_share_softc *sc;
	int live;

	sc = &vs_softc;
	sx_slock(&sc->vs_lock);
	live = sc->vs_firmware_active && !sc->vs_firmware_retired &&
	    sc->vs_firmware.dev == dev && dev != NULL;
	sx_sunlock(&sc->vs_lock);
	return (live);
}

static void
vs_gate_lock_fn(void *ctx)
{

	(void)ctx;
	mtx_lock(&vs_gate_lock);
}

static void
vs_gate_unlock_fn(void *ctx)
{

	(void)ctx;
	mtx_unlock(&vs_gate_lock);
}

static void
vs_gate_enqueue(void *work)
{

	taskqueue_enqueue(taskqueue_thread, work);
}

const struct vsc_gate_ops vs_gate_ops = {
	.lock = vs_gate_lock_fn,
	.unlock = vs_gate_unlock_fn,
	.enqueue = vs_gate_enqueue
};

void
vs_schedule_rebuild(void)
{
	struct vt_share_softc *sc;

	sc = &vs_softc;
	if (!KERNEL_PANICKED() && !kdb_active)
		(void)vsc_gate_submit(&vs_gate, &sc->vs_rebuild_task);
}

void
vt_share_output_park(struct vt_share_output *output)
{

	if (output == NULL)
		return;
	atomic_store_rel_int(&output->parked, 1);
	vs_schedule_rebuild();
}

void
vt_share_output_unpark(struct vt_share_output *output)
{

	if (output == NULL)
		return;
	atomic_store_rel_int(&output->parked, 0);
	vs_schedule_rebuild();
}

int
vt_share_output_unregister(struct vt_share_output *output)
{
	struct vt_share_softc *sc;
	struct vsc_output saved;
	u_int index;
	int error;

	if (output == NULL)
		return (EINVAL);
	sc = &vs_softc;
	sx_xlock(&sc->vs_lock);
	/* Time: O(registered outputs). Space: O(1). */
	for (index = 0; index < sc->vs_noutputs; index++) {
		if (sc->vs_handles[index] == output)
			break;
	}
	if (index == sc->vs_noutputs || !output->provider) {
		sx_xunlock(&sc->vs_lock);
		return (EINVAL);
	}
	saved = sc->vs_core[index];
	sc->vs_noutputs--;
	sc->vs_nproviders--;
	if (index < sc->vs_noutputs) {
		memmove(&sc->vs_handles[index], &sc->vs_handles[index + 1],
		    (sc->vs_noutputs - index) * sizeof(sc->vs_handles[0]));
		memmove(&sc->vs_core[index], &sc->vs_core[index + 1],
		    (sc->vs_noutputs - index) * sizeof(sc->vs_core[0]));
	}
	sc->vs_handles[sc->vs_noutputs] = NULL;
	memset(&sc->vs_core[sc->vs_noutputs], 0, sizeof(sc->vs_core[0]));
	error = vs_rebuild_locked(sc, &sc->vs_config, 1);
	if (error != 0) {
		if (index < sc->vs_noutputs) {
			memmove(&sc->vs_handles[index + 1], &sc->vs_handles[index],
			    (sc->vs_noutputs - index) * sizeof(sc->vs_handles[0]));
			memmove(&sc->vs_core[index + 1], &sc->vs_core[index],
			    (sc->vs_noutputs - index) * sizeof(sc->vs_core[0]));
		}
		sc->vs_handles[index] = output;
		sc->vs_core[index] = saved;
		sc->vs_noutputs++;
		sc->vs_nproviders++;
		sx_xunlock(&sc->vs_lock);
		return (error);
	}
	sx_xunlock(&sc->vs_lock);
	free(output, M_VT_SHARE);
	return (0);
}
