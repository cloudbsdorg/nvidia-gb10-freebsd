/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm.c - the core: backend registry, enumeration, and the layered device
 * model (abstract device, class, family, board decorators).  Nothing here
 * names a chip or a vendor's board: the chip registry (nvrm_chip.c), the
 * family rows of chips/<family>/ and the decorator table hold the data.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"

/* ---- registry ---------------------------------------------------------- */

#define MAX_BACKENDS	8

static const nvrm_backend_ops *registry[MAX_BACKENDS];
static unsigned nregistered;
/* The built-in providers are registered once, by the first select, however
 * many threads race to it (pthread_once: libnvrm links libthr for this). */
static pthread_once_t builtins_once = PTHREAD_ONCE_INIT;
int (*nvrm_issetugid_hook)(void);
void (*nvrm_registry_pause_hook)(void);

int
nvrm_backend_register(const nvrm_backend_ops *ops)
{
	if (nregistered == MAX_BACKENDS)
		return (NVRM_E_INVAL);
	registry[nregistered++] = ops;
	return (NVRM_OK);
}

static void
register_builtins(void)
{
	nvrm_backend_register(&nvrm_backend_rm_ops);
	if (nvrm_registry_pause_hook != NULL)
		nvrm_registry_pause_hook();	/* tests: widen the race window */
	nvrm_backend_register(&nvrm_backend_fake_ops);
}

/* Tests: drop every provider.  The lazy registration is spent first, so a
 * reset registry stays empty until it is filled. */
void
nvrm_registry_reset(void)
{
	pthread_once(&builtins_once, register_builtins);
	nregistered = 0;
}

/* Tests: exactly the two built-in providers. */
void
nvrm_registry_builtin(void)
{
	nvrm_registry_reset();
	register_builtins();
}

unsigned
nvrm_registry_count(void)
{
	return (nregistered);
}

const nvrm_backend_ops *
nvrm_backend_select(const char *name)
{
	const nvrm_backend_ops *best = NULL;
	unsigned i;

	pthread_once(&builtins_once, register_builtins);
	for (i = 0; i < nregistered; i++) {
		if (name != NULL) {
			if (strcmp(registry[i]->name, name) == 0)
				return (registry[i]);
			continue;
		}
		if (!registry[i]->probe())
			continue;
		if (best == NULL || registry[i]->score > best->score)
			best = registry[i];
	}
	return (best);
}

/* ---- context ----------------------------------------------------------- */

static void
set_err(char *err, size_t errlen, const char *msg)
{
	if (err != NULL && errlen > 0)
		snprintf(err, errlen, "%s", msg);
}

/* ---- the layered device model ----------------------------------------- */

static void
unavail(nvrm_u64 *f, int reason, int source)
{
	f->value = 0;
	f->reason = reason;
	f->source = source;
}

static void
avail(nvrm_u64 *f, uint64_t value, int source)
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

static void
get_u64(const nvrm_backend_ops *ops, nvrm_gpu *g, nvrm_u64 *f,
    enum nvrm_prop p, uint32_t arg, uint64_t scale)
{
	uint64_t v;
	int r;

	r = ops->gpu_u64(g, p, arg, &v);
	if (r != 0)
		unavail(f, r, prop_source[p]);
	else
		avail(f, v * scale, prop_source[p]);
}

static void
get_version(const nvrm_backend_ops *ops, nvrm_gpu *g, nvrm_version_field *f,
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
static void
query_identity(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	int r;

	get_u64(ops, g, &info->pci_domain, NVRM_P_PCI_DOMAIN, 0, 1);
	get_u64(ops, g, &info->pci_bus, NVRM_P_PCI_BUS, 0, 1);
	get_u64(ops, g, &info->pci_slot, NVRM_P_PCI_SLOT, 0, 1);
	get_u64(ops, g, &info->pci_function, NVRM_P_PCI_FUNCTION, 0, 1);
	get_u64(ops, g, &info->pci_vendor, NVRM_P_PCI_VENDOR, 0, 1);
	get_u64(ops, g, &info->pci_device, NVRM_P_PCI_DEVICE, 0, 1);
	get_u64(ops, g, &info->pci_subsystem_vendor,
	    NVRM_P_PCI_SUBSYSTEM_VENDOR, 0, 1);
	get_u64(ops, g, &info->pci_subsystem_device,
	    NVRM_P_PCI_SUBSYSTEM_DEVICE, 0, 1);
	get_u64(ops, g, &info->pci_revision, NVRM_P_PCI_REVISION, 0, 1);
	get_u64(ops, g, &info->rm_gpu_id, NVRM_P_RM_GPU_ID, 0, 1);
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
static void
query_chipset(nvrm_device_info *info)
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

static int
nvrm_compute_from_table(nvrm_device_info *info)
{
	uint32_t major, minor;

	if (!NVRM_HAVE(info->architecture) || !NVRM_HAVE(info->implementation) ||
	    !nvrm_compute_capability_for(info->architecture.value,
	    info->implementation.value, &major, &minor))
		return (0);
	avail(&info->compute_capability_major, major, NVRM_S_DERIVED);
	avail(&info->compute_capability_minor, minor, NVRM_S_DERIVED);
	return (1);
}

/* Layer 1, the gpu class: what any compute or graphics GPU reports. */
static void
query_gpu_class(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	uint64_t mask, tpc_mask;
	uint32_t ids[NVRM_MAX_CLASSES];
	unsigned n, gpc, tpcs, k;
	nvrm_u64 raw_sm;
	int r, bad;

	get_u64(ops, g, &info->architecture, NVRM_P_ARCHITECTURE, 0, 1);
	get_u64(ops, g, &info->implementation, NVRM_P_IMPLEMENTATION, 0, 1);
	if (NVRM_HAVE(info->architecture) && NVRM_HAVE(info->implementation))
		avail(&info->chip_id, info->architecture.value +
		    info->implementation.value, NVRM_S_DERIVED);
	else
		unavail(&info->chip_id, NVRM_R_INPUT_MISSING, NVRM_S_DERIVED);

	get_u64(ops, g, &raw_sm, NVRM_P_SM_VERSION, 0, 1);
	if (NVRM_HAVE(raw_sm) && raw_sm.value == 0)
		unavail(&raw_sm, NVRM_R_RM_UNSUPPORTED, NVRM_S_RM);
	info->sm_version_major = raw_sm;
	info->sm_version_minor = raw_sm;
	info->sm_version_major.value >>= 8;
	info->sm_version_minor.value &= 0xff;
	info->rm_sm_version = raw_sm;
	if (!nvrm_compute_from_table(info)) {
		int reason = NVRM_R_INPUT_MISSING;

		/* the table reads architecture and implementation only */
		if (NVRM_HAVE(info->architecture) &&
		    NVRM_HAVE(info->implementation))
			reason = NVRM_R_FAMILY_UNKNOWN;
		unavail(&info->compute_capability_major, reason, NVRM_S_DERIVED);
		unavail(&info->compute_capability_minor, reason, NVRM_S_DERIVED);
	}

	/* GPC, TPC and SM counts from the enabled-unit masks. */
	r = ops->gpu_u64(g, NVRM_P_GPC_MASK, 0, &mask);
	if (r == 0 && (mask >> NVRM_MAX_GPCS) != 0)
		r = NVRM_R_VALUE_UNUSABLE; /* more GPCs than the TPC walk covers */
	if (r != 0) {
		unavail(&info->gpc_count, r, NVRM_S_RM);
		unavail(&info->tpc_count, NVRM_R_INPUT_MISSING, NVRM_S_DERIVED);
		unavail(&info->sm_count, NVRM_R_INPUT_MISSING, NVRM_S_DERIVED);
	} else {
		avail(&info->gpc_count, __builtin_popcountll(mask), NVRM_S_RM);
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
			unavail(&info->tpc_count, bad, NVRM_S_RM);
			unavail(&info->sm_count, NVRM_R_INPUT_MISSING,
			    NVRM_S_DERIVED);
		} else {
			uint64_t per_tpc;

			avail(&info->tpc_count, tpcs, NVRM_S_RM);
			r = ops->gpu_u64(g, NVRM_P_SM_PER_TPC, 0, &per_tpc);
			if (r != 0) {
				unavail(&info->sm_count, r, NVRM_S_RM);
				unavail(&info->mp_per_tpc, r, NVRM_S_RM);
			} else {
				avail(&info->sm_count, tpcs * per_tpc,
				    NVRM_S_DERIVED);
				avail(&info->mp_per_tpc, per_tpc, NVRM_S_RM);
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
			unavail(rows[i].f, reason, NVRM_S_RM);
		else
			avail(rows[i].f, rows[i].v, NVRM_S_RM);
	}
}

/* The limits of the engine, the video memory in use and the host's cache
 * line: what a consumer of the device needs and the class layer does not
 * hold. */
static void
query_engine(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	nvrm_zcull_info zc;
	nvrm_u64 heap;
	uint64_t v;
	int r;

	get_u64(ops, g, &info->max_warps_per_mp, NVRM_P_MAX_WARPS_PER_MP, 0, 1);

	memset(&zc, 0, sizeof(zc));
	r = ops->gpu_zcull(g, &zc);
	set_zcull(info, r, &zc);

	r = ops->host_atom_size(g, &v);
	if (r != 0)
		unavail(&info->nc_flush_granularity, r, NVRM_S_OS);
	else
		avail(&info->nc_flush_granularity, v, NVRM_S_OS);

	get_u64(ops, g, &info->vram_free, NVRM_P_VRAM_FREE, 0, 1024);
	get_u64(ops, g, &heap, NVRM_P_VRAM_HEAP, 0, 1024);
	if (!NVRM_HAVE(heap) || !NVRM_HAVE(info->vram_free))
		unavail(&info->vram_used, NVRM_R_INPUT_MISSING, NVRM_S_DERIVED);
	else if (heap.value < info->vram_free.value)
		unavail(&info->vram_used, NVRM_R_VALUE_UNUSABLE, NVRM_S_DERIVED);
	else
		avail(&info->vram_used, heap.value - info->vram_free.value,
		    NVRM_S_DERIVED);
}

static int
class_listed(const nvrm_list *classes, uint32_t cls)
{
	uint32_t i;

	for (i = 0; i < classes->count; i++)
		if (classes->value[i] == cls)
			return (1);
	return (0);
}

const nvrm_family *
nvrm_family_match(const nvrm_family *table, unsigned n,
    const uint64_t *classes, uint32_t nclasses)
{
	unsigned i;
	uint32_t j;
	int gpfifo, compute;

	for (i = 0; i < n; i++) {
		gpfifo = compute = 0;
		for (j = 0; j < nclasses; j++) {
			if (classes[j] == table[i].cls_gpfifo)
				gpfifo = 1;
			if (classes[j] == table[i].cls_compute)
				compute = 1;
		}
		if (gpfifo && compute)
			return (&table[i]);
	}
	return (NULL);
}

static void
family_class(nvrm_u64 *f, const nvrm_device_info *info, uint32_t cls)
{
	if (cls == 0)
		unavail(f, NVRM_R_FAMILY_NO_CLASS, NVRM_S_FAMILY);
	else if (!class_listed(&info->classes, cls))
		unavail(f, NVRM_R_CLASS_ABSENT, NVRM_S_FAMILY);
	else
		avail(f, cls, NVRM_S_FAMILY);
}

/* Layer 2, the family: values only the chip family table knows. */
void
nvrm_apply_family(nvrm_device_info *info, const nvrm_family *table,
    unsigned n)
{
	const nvrm_family *fam = NULL;
	int reason;
	unsigned i, k;

	if (!NVRM_HAVE(info->classes))
		reason = NVRM_R_INPUT_MISSING;
	else {
		fam = nvrm_family_match(table, n, info->classes.value,
		    info->classes.count);
		reason = NVRM_R_FAMILY_UNKNOWN;
	}

	info->family.source = NVRM_S_FAMILY;
	info->page_sizes.source = NVRM_S_FAMILY;
	info->page_sizes.count = 0;
	if (fam == NULL) {
		info->family.reason = reason;
		info->family.value[0] = '\0';
		/* CPD-OFF -- one unavailable value per member, as the monitor's */
		unavail(&info->cls_gpfifo, reason, NVRM_S_FAMILY);
		unavail(&info->cls_compute, reason, NVRM_S_FAMILY);
		unavail(&info->cls_eng3d, reason, NVRM_S_FAMILY);
		unavail(&info->cls_copy, reason, NVRM_S_FAMILY);
		unavail(&info->cls_eng2d, reason, NVRM_S_FAMILY);
		unavail(&info->cls_m2mf, reason, NVRM_S_FAMILY);
		unavail(&info->cls_vdec, reason, NVRM_S_FAMILY);
		unavail(&info->max_blocks_per_mp, reason, NVRM_S_FAMILY);
		unavail(&info->max_smem_per_wg, reason, NVRM_S_FAMILY);
		/* CPD-ON */
		info->sm_smem_sizes.source = NVRM_S_FAMILY;
		info->sm_smem_sizes.reason = reason;
		info->sm_smem_sizes.count = 0;
		info->page_sizes.reason = reason;
		return;
	}
	info->family.reason = NVRM_R_NONE;
	snprintf(info->family.value, sizeof(info->family.value), "%s",
	    fam->name);
	family_class(&info->cls_gpfifo, info, fam->cls_gpfifo);
	family_class(&info->cls_compute, info, fam->cls_compute);
	family_class(&info->cls_eng3d, info, fam->cls_eng3d);
	family_class(&info->cls_copy, info, fam->cls_copy);
	family_class(&info->cls_eng2d, info, fam->cls_eng2d);
	family_class(&info->cls_m2mf, info, fam->cls_m2mf);
	family_class(&info->cls_vdec, info, fam->cls_vdec);

	/* What only the family knows: the blocks a multiprocessor holds and
	 * the shared memory.  A family that does not say has no value of
	 * this kind. */
	if (fam->max_blocks_per_mp == 0)
		unavail(&info->max_blocks_per_mp, NVRM_R_FAMILY_NO_VALUE,
		    NVRM_S_FAMILY);
	else
		avail(&info->max_blocks_per_mp, fam->max_blocks_per_mp,
		    NVRM_S_FAMILY);
	if (fam->max_smem_per_wg == 0)
		unavail(&info->max_smem_per_wg, NVRM_R_FAMILY_NO_VALUE,
		    NVRM_S_FAMILY);
	else
		avail(&info->max_smem_per_wg, fam->max_smem_per_wg, NVRM_S_FAMILY);
	info->sm_smem_sizes.source = NVRM_S_FAMILY;
	info->sm_smem_sizes.count = 0;
	if (fam->sm_smem_sizes[0] == 0) {
		info->sm_smem_sizes.reason = NVRM_R_FAMILY_NO_VALUE;
	} else {
		info->sm_smem_sizes.reason = NVRM_R_NONE;
		for (i = 0, k = 0; i < NVRM_MAX_SMEM &&
		    fam->sm_smem_sizes[i] != 0; i++)
			info->sm_smem_sizes.value[k++] = fam->sm_smem_sizes[i];
		info->sm_smem_sizes.count = k;
	}

	/* Page sizes: the row's sizes, capped by what the RM says is usable. */
	if (!NVRM_HAVE(info->max_page_size)) {
		info->page_sizes.reason = NVRM_R_INPUT_MISSING;
		return;
	}
	info->page_sizes.reason = NVRM_R_NONE;
	for (i = 0, k = 0; i < NVRM_MAX_PAGE_SIZES && fam->page_sizes[i] != 0;
	    i++)
		if (fam->page_sizes[i] <= info->max_page_size.value)
			info->page_sizes.value[k++] = fam->page_sizes[i];
	info->page_sizes.count = k;
}

/* Layer 3, board decorators: options only, never support. */
void
nvrm_apply_decorators(nvrm_device_info *info, const nvrm_decorator *table)
{
	const nvrm_decorator *d;
	unsigned i;

	info->ndecorators = 0;
	if (!NVRM_HAVE(info->pci_subsystem_vendor) ||
	    !NVRM_HAVE(info->pci_subsystem_device))
		return;
	for (d = table; d->name != NULL; d++) {
		if (d->subsystem_vendor != info->pci_subsystem_vendor.value ||
		    d->subsystem_device != info->pci_subsystem_device.value)
			continue;
		if (info->ndecorators == NVRM_MAX_DECORATORS)
			break;
		info->decorators[info->ndecorators++] = d->name;
		for (i = 0; i < NVRM_NCAPS && d->caps[i].index >= 0; i++) {
			if ((unsigned)d->caps[i].index >= NVRM_NCAPS)
				continue;	/* a bad row must not write past caps[] */
			avail(&info->caps[d->caps[i].index],
			    d->caps[i].value != 0, NVRM_S_BOARD);
		}
	}
}

void
nvrm_query_device(const nvrm_backend_ops *ops, nvrm_gpu *g,
    nvrm_device_info *info)
{
	const nvrm_family *rows;
	unsigned i, nrows;

	nvrm_info_init(info);
	query_identity(ops, g, info);
	get_version(ops, g, &info->vbios, NVRM_SP_VBIOS, 16);
	get_version(ops, g, &info->gsp_firmware, NVRM_SP_GSP_FIRMWARE, 10);
	query_gpu_class(ops, g, info);
	query_chipset(info);
	query_engine(ops, g, info);

	get_u64(ops, g, &info->vram_size, NVRM_P_VRAM_KB, 0, 1024);
	get_u64(ops, g, &info->bar1_size, NVRM_P_BAR1_KB, 0, 1024);
	get_u64(ops, g, &info->max_page_size, NVRM_P_MAX_PAGE_SIZE, 0, 1);
	get_u64(ops, g, &info->numa_node, NVRM_P_NUMA_NODE, 0, 1);
	for (i = 0; i < NVRM_NCAPS; i++)
		get_u64(ops, g, &info->caps[i], NVRM_P_CAP_DMABUF + i, 0, 1);
	/* What the library derives from the backend: a channel releases and
	 * acquires GPU semaphores, an OS event wakes a CPU wait. */
	avail(&info->lib_caps[NVRM_LIBCAP_SEMAPHORES], ops->chan != NULL,
	    NVRM_S_DERIVED);
	avail(&info->lib_caps[NVRM_LIBCAP_EVENTS], ops->event != NULL,
	    NVRM_S_DERIVED);

	rows = nvrm_family_rows(&nrows);
	nvrm_apply_family(info, rows, nrows);
	nvrm_apply_decorators(info, nvrm_decorator_table);
}

/* ---- enumeration ------------------------------------------------------- */

/* 1 when any value failed because the system call itself failed. */
static int
info_has_call_failure(nvrm_device_info *info)
{
	unsigned i;

	for (i = 0; i < nvrm_nfields; i++) {
		if (nvrm_fields[i].kind == NVRM_K_VERSION) {
			const nvrm_version_field *v = (const nvrm_version_field *)
			    ((const char *)info + nvrm_fields[i].offset);

			if (!v->version.available && strcmp(v->version.reason,
			    nvrm_reason_id(NVRM_R_OS_CALL_FAILED)) == 0)
				return (1);
		} else if (*nvrm_field_reason(info, &nvrm_fields[i]) ==
		    NVRM_R_OS_CALL_FAILED)
			return (1);
	}
	for (i = 0; i < NVRM_NCAPS; i++)
		if (info->caps[i].reason == NVRM_R_OS_CALL_FAILED)
			return (1);
	return (0);
}

static void
free_ctx(nvrm_ctx *ctx)
{
	unsigned i;

	for (i = 0; i < ctx->ndev; i++)
		ctx->ops->gpu_close(ctx->dev[i].gpu);
	ctx->ops->close(ctx->be);
	free(ctx);
}

/* The backend named by the options, else NVRM_BACKEND (not in a set-id
 * process), else the best usable one.  NULL, with err set, when none. */
static const nvrm_backend_ops *
choose_backend(const nvrm_enum_opts *opts, char *err, size_t errlen)
{
	const nvrm_backend_ops *ops;
	const char *name;
	int tainted;

	name = opts != NULL ? opts->backend : NULL;
	if (name == NULL) {
		tainted = nvrm_issetugid_hook != NULL ?
		    nvrm_issetugid_hook() : issetugid();
		if (!tainted)
			name = getenv("NVRM_BACKEND");
	}
	if (name != NULL && name[0] == '\0')
		name = NULL;
	ops = nvrm_backend_select(name);
	if (ops == NULL)
		set_err(err, errlen, name != NULL ?
		    "no such backend (known: rm, fake)" :
		    "no usable backend: /dev/nvidiactl is missing, so the "
		    "NVIDIA kernel module is not loaded (kldload nvidia); for "
		    "tests without hardware select the fake backend "
		    "(opts->backend = \"fake\", or NVRM_BACKEND=fake unless "
		    "the process is set-user-ID)");
	return (ops);
}

/* Attach the GPUs the backend lists and query each one. */
static int
open_devices(nvrm_ctx *ctx, char *err, size_t errlen)
{
	uint32_t ids[NVRM_MAX_GPUS];
	char msg[96];
	unsigned n, i;
	int rc;

	rc = ctx->ops->list_gpus(ctx->be, ids, NVRM_MAX_GPUS, &n, err, errlen);
	/* No GPU is a result, not an error: the context holds zero devices. */
	for (i = 0; rc == NVRM_OK && i < n; i++) {
		rc = ctx->ops->gpu_open(ctx->be, ids[i], &ctx->dev[i].gpu, err,
		    errlen);
		if (rc != NVRM_OK)
			break;
		ctx->dev[i].ctx = ctx;
		ctx->dev[i].index = i;
		ctx->ndev = i + 1;
		nvrm_query_device(ctx->ops, ctx->dev[i].gpu, &ctx->dev[i].info);
		if (info_has_call_failure(&ctx->dev[i].info)) {
			snprintf(msg, sizeof(msg), "a system call to the "
			    "driver failed while reading GPU %u", i);
			set_err(err, errlen, msg);
			rc = NVRM_E_IO;
		}
	}
	return (rc);
}

int
nvrm_enumerate(nvrm_ctx **ctxp, const nvrm_enum_opts *opts, char *err,
    size_t errlen)
{
	const nvrm_backend_ops *ops;
	nvrm_ctx *ctx;
	int rc;

	*ctxp = NULL;
	set_err(err, errlen, "");
	if (opts != NULL && (opts->flags & ~NVRM_ENUM_KNOWN_FLAGS) != 0) {
		set_err(err, errlen, "unknown enumeration flags: the options "
		    "were built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	if (opts != NULL && (opts->reserved[0] | opts->reserved[1] |
	    opts->reserved[2] | opts->reserved[3]) != 0) {
		set_err(err, errlen, "nvrm_enum_opts.reserved must be zero: "
		    "the options were built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	ops = choose_backend(opts, err, errlen);
	if (ops == NULL)
		return (NVRM_E_NOBACKEND);
	ctx = NVRM_CALLOC(1, sizeof(*ctx));
	if (ctx == NULL) {
		set_err(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	ctx->ops = ops;
	rc = ops->open(&ctx->be, err, errlen);
	if (rc != NVRM_OK) {
		free(ctx);
		return (rc);
	}
	ops->running_version(ctx->be, &ctx->running);
	ops->driver_version(ctx->be, &ctx->driver);
	ops->rm_api_version(ctx->be, &ctx->rm_api);
	rc = open_devices(ctx, err, errlen);
	if (rc == NVRM_OK)
		rc = ops->limit(ctx->be, opts != NULL &&
		    (opts->flags & NVRM_ENUM_ALLOW_ALLOC) != 0);
	if (rc == NVRM_E_CAPSICUM)
		set_err(err, errlen,
		    "cannot limit the descriptors for capability mode");
	if (rc != NVRM_OK) {
		free_ctx(ctx);
		return (rc);
	}
	/* Before the tool enters capability mode: see nvrm_monitor.c. */
	nvrm_monitor_names_snapshot();
	*ctxp = ctx;
	return (NVRM_OK);
}

void
nvrm_close(nvrm_ctx *ctx)
{
	if (ctx != NULL)
		free_ctx(ctx);
}

const char *
nvrm_backend_name(const nvrm_ctx *ctx)
{
	return (ctx->ops->name);
}

const nvrm_str *
nvrm_rm_running_version(const nvrm_ctx *ctx)
{
	return (&ctx->running);
}

#define NVRM_LIBRARY_VERSION_STRING \
	NVRM_STRINGIFY(NVRM_API_MAJOR) "." NVRM_STRINGIFY(NVRM_API_MINOR) ".0"
#define NVRM_SYMBOL_VERSION_STRING \
	"NVRM_" NVRM_STRINGIFY(NVRM_API_MAJOR) "." NVRM_STRINGIFY(NVRM_API_MINOR)

static nvrm_version built_for_version, library_version, symbol_version;
static pthread_once_t versions_once = PTHREAD_ONCE_INIT;

static void
init_versions(void)
{
	(void)nvrm_version_parse(NVRM_RM_VERSION, 10, &built_for_version);
	(void)nvrm_version_parse(NVRM_LIBRARY_VERSION_STRING, 10,
	    &library_version);
	memset(&symbol_version, 0, sizeof(symbol_version));
	snprintf(symbol_version.string, sizeof(symbol_version.string), "%s",
	    NVRM_SYMBOL_VERSION_STRING);
	symbol_version.parts[0] = NVRM_API_MAJOR;
	symbol_version.parts[1] = NVRM_API_MINOR;
	symbol_version.width[0] = symbol_version.width[1] = 1;
	symbol_version.nparts = 2;
	symbol_version.available = 1;
}

const nvrm_version *
nvrm_driver_version(const nvrm_ctx *ctx)
{
	return (&ctx->driver);
}

const nvrm_version *
nvrm_rm_api_version(const nvrm_ctx *ctx)
{
	return (&ctx->rm_api);
}

const nvrm_version *
nvrm_built_for_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&built_for_version);
}

const nvrm_version *
nvrm_library_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&library_version);
}

const nvrm_version *
nvrm_symbol_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&symbol_version);
}

unsigned
nvrm_device_count(const nvrm_ctx *ctx)
{
	return (ctx->ndev);
}

nvrm_device *
nvrm_device_get(const nvrm_ctx *ctx, unsigned index)
{
	if (index >= ctx->ndev)
		return (NULL);
	return ((nvrm_device *)&ctx->dev[index]);
}

const nvrm_device_info *
nvrm_device_info_get(const nvrm_device *dev)
{
	return (&dev->info);
}

int
nvrm_device_refresh(nvrm_device *dev)
{
	nvrm_query_device(dev->ctx->ops, dev->gpu, &dev->info);
	return (info_has_call_failure(&dev->info) ? NVRM_E_IO : NVRM_OK);
}
