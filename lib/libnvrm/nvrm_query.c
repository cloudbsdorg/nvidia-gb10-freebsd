/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_query.c - the layered device model, the lower layers: the abstract
 *   device and the GPU class.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_core_priv.h"

/* ---- context ----------------------------------------------------------- */

void
nvrm_core_set_err(char *err, size_t errlen, const char *msg)
{
	if (err != NULL && errlen > 0)
		snprintf(err, errlen, "%s", msg);
}

/* ---- the layered device model ----------------------------------------- */

void
nvrm_core_unavail(nvrm_u64 *f, int reason, int source)
{
	f->value = 0;
	f->reason = reason;
	f->source = source;
}

void
nvrm_core_avail(nvrm_u64 *f, uint64_t value, int source)
{
	f->value = value;
	f->reason = NVRM_R_NONE;
	f->source = source;
}

/* A string field: the value, or the reason it is not there. */
static void
set_str(nvrm_str *f, const char *value, int reason, int source)
{
	memset(f->value, 0, sizeof(f->value));
	if (value != NULL)
		snprintf(f->value, sizeof(f->value), "%s", value);
	f->reason = reason;
	f->source = source;
}

void
nvrm_info_init(nvrm_device_info *info)
{
	unsigned i;

	memset(info, 0, sizeof(*info));
	for (i = 0; i < nvrm_nfields; i++) {
		if (nvrm_fields[i].kind == NVRM_K_VERSION) {
			nvrm_version_field *v = (nvrm_version_field *)
			    ((char *)info + nvrm_fields[i].offset);

			v->version.reason = nvrm_reason_id(NVRM_R_NOT_QUERIED);
		} else
			*nvrm_field_reason(info, &nvrm_fields[i]) =
			    NVRM_R_NOT_QUERIED;
	}
	for (i = 0; i < NVRM_NCAPS; i++)
		info->caps[i].reason = NVRM_R_NOT_QUERIED;
	for (i = 0; i < NVRM_NLIBCAPS; i++)
		info->lib_caps[i].reason = NVRM_R_NOT_QUERIED;
}

/* CPD-OFF -- a table of one entry per property, like the fake's profile data */
static const int prop_source[NVRM_P_COUNT] = {
	[NVRM_P_PCI_DOMAIN] = NVRM_S_OS,
	[NVRM_P_PCI_BUS] = NVRM_S_OS,
	[NVRM_P_PCI_SLOT] = NVRM_S_OS,
	[NVRM_P_PCI_FUNCTION] = NVRM_S_OS,
	[NVRM_P_PCI_VENDOR] = NVRM_S_OS,
	[NVRM_P_PCI_DEVICE] = NVRM_S_OS,
	[NVRM_P_PCI_SUBSYSTEM_VENDOR] = NVRM_S_RM,
	[NVRM_P_PCI_SUBSYSTEM_DEVICE] = NVRM_S_RM,
	[NVRM_P_PCI_REVISION] = NVRM_S_RM,
	[NVRM_P_RM_GPU_ID] = NVRM_S_RM,
	[NVRM_P_ARCHITECTURE] = NVRM_S_RM,
	[NVRM_P_IMPLEMENTATION] = NVRM_S_RM,
	[NVRM_P_SM_VERSION] = NVRM_S_RM,
	[NVRM_P_SM_PER_TPC] = NVRM_S_RM,
	[NVRM_P_GPC_MASK] = NVRM_S_RM,
	[NVRM_P_TPC_MASK] = NVRM_S_RM,
	[NVRM_P_VRAM_KB] = NVRM_S_RM,
	[NVRM_P_BAR1_KB] = NVRM_S_RM,
	[NVRM_P_MAX_PAGE_SIZE] = NVRM_S_RM,
	[NVRM_P_NUMA_NODE] = NVRM_S_RM,
	[NVRM_P_MAX_WARPS_PER_MP] = NVRM_S_RM,
	[NVRM_P_VRAM_HEAP] = NVRM_S_RM,
	[NVRM_P_VRAM_FREE] = NVRM_S_RM,
	[NVRM_P_CAP_DMABUF] = NVRM_S_RM,
	[NVRM_P_CAP_ATS] = NVRM_S_RM,
	[NVRM_P_CAP_SELF_HOSTED] = NVRM_S_RM,
	[NVRM_P_CAP_DISPLAY] = NVRM_S_RM,
	[NVRM_P_CAP_SOC] = NVRM_S_RM,
	[NVRM_P_CAP_COHERENT_MEMORY] = NVRM_S_RM,
	[NVRM_P_CAP_OS_DEVICE_WC] = NVRM_S_OS,
};
/* CPD-ON */

void
nvrm_core_get_u64(const nvrm_backend_ops *ops, nvrm_gpu *g, nvrm_u64 *f,
    enum nvrm_prop p, uint32_t arg, uint64_t scale)
{
	uint64_t v;
	int r;

	r = ops->gpu_u64(g, p, arg, &v);
	if (r != 0)
		nvrm_core_unavail(f, r, prop_source[p]);
	else
		nvrm_core_avail(f, v * scale, prop_source[p]);
}

void
nvrm_core_get_version(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_version_field *f,
    enum nvrm_sprop p, unsigned base)
{
	char raw[NVRM_VERSION_STRING_MAX + 1];
	int r;

	r = ops->gpu_str(g, p, raw, sizeof(raw));
	f->source = NVRM_S_RM;
	if (r != 0) {
		memset(&f->version, 0, sizeof(f->version));
		f->version.reason = nvrm_reason_id(r);
		return;
	}
	(void)nvrm_version_parse(raw, base, &f->version);
}

/* Layer 0, the abstract device: identity. */
void
nvrm_core_query_identity(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	int r;

	nvrm_core_get_u64(ops, g, &info->pci_domain, NVRM_P_PCI_DOMAIN, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_bus, NVRM_P_PCI_BUS, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_slot, NVRM_P_PCI_SLOT, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_function, NVRM_P_PCI_FUNCTION, 0,
	    1);
	nvrm_core_get_u64(ops, g, &info->pci_vendor, NVRM_P_PCI_VENDOR, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_device, NVRM_P_PCI_DEVICE, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_subsystem_vendor,
	    NVRM_P_PCI_SUBSYSTEM_VENDOR, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_subsystem_device,
	    NVRM_P_PCI_SUBSYSTEM_DEVICE, 0, 1);
	nvrm_core_get_u64(ops, g, &info->pci_revision, NVRM_P_PCI_REVISION, 0,
	    1);
	nvrm_core_get_u64(ops, g, &info->rm_gpu_id, NVRM_P_RM_GPU_ID, 0, 1);
	r = ops->gpu_str(g, NVRM_SP_UUID, info->uuid.value,
	    sizeof(info->uuid.value));
	info->uuid.reason = r;
	info->uuid.source = NVRM_S_RM;
	r = ops->gpu_str(g, NVRM_SP_DEVICE_NAME, info->device_name.value,
	    sizeof(info->device_name.value));
	info->device_name.reason = r;
	info->device_name.source = NVRM_S_RM;
}

/* The name of the chipset: what the architecture and the implementation
 * say the chip is.  It is a name, not a number the caller has to know. */
void
nvrm_core_query_chipset(nvrm_device_info *info)
{
	const char *name;

	if (!NVRM_HAVE(info->architecture) || !NVRM_HAVE(info->implementation)) {
		set_str(&info->chipset_name, NULL, NVRM_R_INPUT_MISSING,
		    NVRM_S_DERIVED);
		return;
	}
	name = nvrm_chipset_name_for(info->architecture.value,
	    info->implementation.value);
	if (name == NULL)
		set_str(&info->chipset_name, NULL, NVRM_R_FAMILY_UNKNOWN,
		    NVRM_S_DERIVED);
	else
		set_str(&info->chipset_name, name, NVRM_R_NONE, NVRM_S_DERIVED);
}

/*
 * The compute capability of the device: the row of its own chip when it has
 * one; else the row of its architecture that answers the SM version the RM
 * reports (the number is the key to a row, never a value to compute with);
 * else none, with the reason.  A chip that has a row whose SM version is not
 * the one the RM reports keeps its row, and says so.
 */
static void
nvrm_compute_capability(nvrm_device_info *info)
{
	const nvrm_compute_row *own = NULL, *by_sm = NULL, *row;
	int reason = NVRM_R_INPUT_MISSING;
	int have_sm = NVRM_HAVE(info->rm_sm_version);

	if (NVRM_HAVE(info->architecture) && NVRM_HAVE(info->implementation)) {
		own = nvrm_compute_row_for(info->architecture.value,
		    info->implementation.value);
		reason = NVRM_R_FAMILY_UNKNOWN;
	}
	if (own == NULL && NVRM_HAVE(info->architecture) &&
	    NVRM_HAVE(info->implementation) && have_sm &&
	    nvrm_chip_architecture_known(info->architecture.value)) {
		by_sm = nvrm_compute_row_for_sm(info->architecture.value,
		    info->rm_sm_version.value);
		reason = NVRM_R_SM_VERSION_UNKNOWN;
	}
	row = own != NULL ? own : by_sm;
	if (row == NULL) {
		nvrm_core_unavail(&info->compute_capability_major, reason,
		    NVRM_S_DERIVED);
		nvrm_core_unavail(&info->compute_capability_minor, reason,
		    NVRM_S_DERIVED);
		nvrm_core_unavail(&info->compute_capability_row, reason,
		    NVRM_S_DERIVED);
		nvrm_core_unavail(&info->sm_version_agrees, reason,
		    NVRM_S_DERIVED);
		return;
	}
	nvrm_core_avail(&info->compute_capability_major, row->major,
	    own != NULL ? NVRM_S_DERIVED : NVRM_S_SM_VERSION);
	nvrm_core_avail(&info->compute_capability_minor, row->minor,
	    own != NULL ? NVRM_S_DERIVED : NVRM_S_SM_VERSION);
	nvrm_core_avail(&info->compute_capability_row, row->implementation,
	    own != NULL ? NVRM_S_DERIVED : NVRM_S_SM_VERSION);
	if (own != NULL && have_sm)
		nvrm_core_avail(&info->sm_version_agrees,
		    own->rm_sm == info->rm_sm_version.value, NVRM_S_DERIVED);
	else if (own != NULL)
		nvrm_core_unavail(&info->sm_version_agrees,
		    NVRM_R_INPUT_MISSING, NVRM_S_DERIVED);
	else
		nvrm_core_avail(&info->sm_version_agrees, 1, NVRM_S_SM_VERSION);
}

/* Layer 1, the gpu class: what any compute or graphics GPU reports. */
void
nvrm_core_query_gpu_class(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	uint64_t mask, tpc_mask;
	uint32_t ids[NVRM_MAX_CLASSES];
	unsigned n, gpc, tpcs, k;
	nvrm_u64 raw_sm;
	int r, bad;

	nvrm_core_get_u64(ops, g, &info->architecture, NVRM_P_ARCHITECTURE, 0,
	    1);
	nvrm_core_get_u64(ops, g, &info->implementation,
	    NVRM_P_IMPLEMENTATION, 0, 1);
	if (NVRM_HAVE(info->architecture) && NVRM_HAVE(info->implementation))
		nvrm_core_avail(&info->chip_id, info->architecture.value +
		    info->implementation.value, NVRM_S_DERIVED);
	else
		nvrm_core_unavail(&info->chip_id, NVRM_R_INPUT_MISSING,
		    NVRM_S_DERIVED);

	nvrm_core_get_u64(ops, g, &raw_sm, NVRM_P_SM_VERSION, 0, 1);
	if (NVRM_HAVE(raw_sm) && raw_sm.value == 0)
		nvrm_core_unavail(&raw_sm, NVRM_R_RM_UNSUPPORTED, NVRM_S_RM);
	info->sm_version_major = raw_sm;
	info->sm_version_minor = raw_sm;
	info->sm_version_major.value >>= 8;
	info->sm_version_minor.value &= 0xff;
	info->rm_sm_version = raw_sm;
	nvrm_compute_capability(info);

	/* GPC, TPC and SM counts from the enabled-unit masks. */
	r = ops->gpu_u64(g, NVRM_P_GPC_MASK, 0, &mask);
	if (r == 0 && (mask >> NVRM_MAX_GPCS) != 0)
		r = NVRM_R_VALUE_UNUSABLE; /* more GPCs than the TPC walk covers */
	if (r != 0) {
		nvrm_core_unavail(&info->gpc_count, r, NVRM_S_RM);
		nvrm_core_unavail(&info->tpc_count, NVRM_R_INPUT_MISSING,
		    NVRM_S_DERIVED);
		nvrm_core_unavail(&info->sm_count, NVRM_R_INPUT_MISSING,
		    NVRM_S_DERIVED);
	} else {
		nvrm_core_avail(&info->gpc_count, __builtin_popcountll(mask),
		    NVRM_S_RM);
		tpcs = 0;
		bad = 0;
		for (gpc = 0; gpc < NVRM_MAX_GPCS; gpc++) {
			if ((mask & (1ULL << gpc)) == 0)
				continue;
			r = ops->gpu_u64(g, NVRM_P_TPC_MASK, gpc, &tpc_mask);
			if (r != 0) {
				bad = r;
				break;
			}
			tpcs += __builtin_popcountll(tpc_mask);
		}
		if (bad != 0) {
			nvrm_core_unavail(&info->tpc_count, bad, NVRM_S_RM);
			nvrm_core_unavail(&info->sm_count, NVRM_R_INPUT_MISSING,
			    NVRM_S_DERIVED);
		} else {
			uint64_t per_tpc;

			nvrm_core_avail(&info->tpc_count, tpcs, NVRM_S_RM);
			r = ops->gpu_u64(g, NVRM_P_SM_PER_TPC, 0, &per_tpc);
			if (r != 0) {
				nvrm_core_unavail(&info->sm_count, r,
				    NVRM_S_RM);
				nvrm_core_unavail(&info->mp_per_tpc, r,
				    NVRM_S_RM);
			} else {
				nvrm_core_avail(&info->sm_count, tpcs * per_tpc,
				    NVRM_S_DERIVED);
				nvrm_core_avail(&info->mp_per_tpc, per_tpc,
				    NVRM_S_RM);
			}
		}
	}

	/* The class list. */
	info->classes.source = NVRM_S_RM;
	info->classes.count = 0;
	r = ops->gpu_classes(g, ids, NVRM_MAX_CLASSES, &n);
	info->classes.reason = r;
	if (r == 0) {
		info->classes.count = n;
		for (k = 0; k < n; k++)
			info->classes.value[k] = ids[k];
	}
}

/* The zcull information: six numbers, all from one call. */
static void
set_zcull(nvrm_device_info *info, int reason, const nvrm_zcull_info *zc)
{
	struct {
		nvrm_u64	*f;
		uint64_t	v;
	} rows[6];
	unsigned i;

	rows[0].f = &info->zcull_width_align_pixels;
	rows[0].v = zc->width_align_pixels;
	rows[1].f = &info->zcull_height_align_pixels;
	rows[1].v = zc->height_align_pixels;
	rows[2].f = &info->zcull_aliquot_total;
	rows[2].v = zc->aliquot_total;
	rows[3].f = &info->zcull_region_multiplier;
	rows[3].v = zc->region_multiplier;
	rows[4].f = &info->zcull_region_header_bytes;
	rows[4].v = zc->region_header_bytes;
	rows[5].f = &info->zcull_subregion_header_bytes;
	rows[5].v = zc->subregion_header_bytes;
	for (i = 0; i < 6; i++) {
		if (reason != 0)
			nvrm_core_unavail(rows[i].f, reason, NVRM_S_RM);
		else
			nvrm_core_avail(rows[i].f, rows[i].v, NVRM_S_RM);
	}
}

/* The limits of the engine, the video memory in use and the host's cache
 * line: what a consumer of the device needs and the class layer does not
 * hold. */
void
nvrm_core_query_engine(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	nvrm_zcull_info zc;
	nvrm_u64 heap;
	uint64_t v;
	int r;

	nvrm_core_get_u64(ops, g, &info->max_warps_per_mp,
	    NVRM_P_MAX_WARPS_PER_MP, 0, 1);

	memset(&zc, 0, sizeof(zc));
	r = ops->gpu_zcull(g, &zc);
	set_zcull(info, r, &zc);

	r = ops->host_atom_size(g, &v);
	if (r != 0)
		nvrm_core_unavail(&info->nc_flush_granularity, r, NVRM_S_OS);
	else
		nvrm_core_avail(&info->nc_flush_granularity, v, NVRM_S_OS);

	nvrm_core_get_u64(ops, g, &info->vram_free, NVRM_P_VRAM_FREE, 0, 1024);
	nvrm_core_get_u64(ops, g, &heap, NVRM_P_VRAM_HEAP, 0, 1024);
	if (!NVRM_HAVE(heap) || !NVRM_HAVE(info->vram_free))
		nvrm_core_unavail(&info->vram_used, NVRM_R_INPUT_MISSING,
		    NVRM_S_DERIVED);
	else if (heap.value < info->vram_free.value)
		nvrm_core_unavail(&info->vram_used, NVRM_R_VALUE_UNUSABLE,
		    NVRM_S_DERIVED);
	else
		nvrm_core_avail(&info->vram_used,
		    heap.value - info->vram_free.value,
		    NVRM_S_DERIVED);
}
