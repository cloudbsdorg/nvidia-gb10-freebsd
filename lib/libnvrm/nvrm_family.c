/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_family.c - the layered device model, the upper layers: the chip family,
 *   the board decorators and the query of one device.
 */

#include <stdint.h>
#include <stdio.h>

#include "nvrm_core_priv.h"

static int
class_listed(const nvrm_list *classes, uint32_t cls)
{
	uint32_t i;

	for (i = 0; i < classes->count; i++)
		if (classes->value[i] == cls)
			return (1);
	return (0);
}

/* The row a device is: of the rows of its architecture, the one that names
 * its implementation, else the default row (the first of the architecture
 * that names none).  Only the architecture and the implementation decide. */
const nvrm_family *
nvrm_family_match(const nvrm_family *table, unsigned n, uint64_t architecture,
    uint64_t implementation)
{
	const nvrm_family *dflt = NULL;
	unsigned i, k;

	for (i = 0; i < n; i++) {
		if (architecture == 0 || table[i].architecture != architecture)
			continue;
		if (table[i].impls == NULL) {
			if (dflt == NULL)
				dflt = &table[i];
			continue;
		}
		for (k = 0; table[i].impls[k] != UINT64_MAX; k++)
			if (table[i].impls[k] == implementation)
				return (&table[i]);
	}
	return (dflt);
}

static void
family_class(nvrm_u64 *f, const nvrm_device_info *info, uint32_t cls)
{
	if (cls == 0)
		nvrm_core_unavail(f, NVRM_R_FAMILY_NO_CLASS, NVRM_S_FAMILY);
	else if (!class_listed(&info->classes, cls))
		nvrm_core_unavail(f, NVRM_R_CLASS_ABSENT, NVRM_S_FAMILY);
	else
		nvrm_core_avail(f, cls, NVRM_S_FAMILY);
}

/* Layer 2, the family: values only the chip family table knows. */
void
nvrm_apply_family(nvrm_device_info *info, const nvrm_family *table,
    unsigned n)
{
	const nvrm_family *fam = NULL;
	int reason;
	unsigned i, k;

	if (!NVRM_HAVE(info->architecture) || !NVRM_HAVE(info->implementation))
		reason = NVRM_R_INPUT_MISSING;
	else {
		fam = nvrm_family_match(table, n, info->architecture.value,
		    info->implementation.value);
		reason = NVRM_R_FAMILY_UNKNOWN;
	}

	info->family.source = NVRM_S_FAMILY;
	info->page_sizes.source = NVRM_S_FAMILY;
	info->page_sizes.count = 0;
	if (fam == NULL) {
		info->family.reason = reason;
		info->family.value[0] = '\0';
		/* CPD-OFF -- one unavailable value per member, as the
		 * monitor's */
		nvrm_core_unavail(&info->cls_gpfifo, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_compute, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_eng3d, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_copy, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_eng2d, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_m2mf, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->cls_vdec, reason, NVRM_S_FAMILY);
		nvrm_core_unavail(&info->max_blocks_per_mp, reason,
		    NVRM_S_FAMILY);
		nvrm_core_unavail(&info->max_smem_per_wg, reason,
		    NVRM_S_FAMILY);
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
		nvrm_core_unavail(&info->max_blocks_per_mp,
		    NVRM_R_FAMILY_NO_VALUE,
		    NVRM_S_FAMILY);
	else
		nvrm_core_avail(&info->max_blocks_per_mp,
		    fam->max_blocks_per_mp,
		    NVRM_S_FAMILY);
	if (fam->max_smem_per_wg == 0)
		nvrm_core_unavail(&info->max_smem_per_wg,
		    NVRM_R_FAMILY_NO_VALUE,
		    NVRM_S_FAMILY);
	else
		nvrm_core_avail(&info->max_smem_per_wg, fam->max_smem_per_wg,
		    NVRM_S_FAMILY);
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
			nvrm_core_avail(&info->caps[d->caps[i].index],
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
	nvrm_core_query_identity(ops, g, info);
	nvrm_core_get_version(ops, g, &info->vbios, NVRM_SP_VBIOS, 16);
	nvrm_core_get_version(ops, g, &info->gsp_firmware,
	    NVRM_SP_GSP_FIRMWARE, 10);
	nvrm_core_query_gpu_class(ops, g, info);
	nvrm_core_query_chipset(info);
	nvrm_core_query_engine(ops, g, info);

	nvrm_core_get_u64(ops, g, &info->vram_size, NVRM_P_VRAM_KB, 0, 1024);
	nvrm_core_get_u64(ops, g, &info->bar1_size, NVRM_P_BAR1_KB, 0, 1024);
	nvrm_core_get_u64(ops, g, &info->max_page_size, NVRM_P_MAX_PAGE_SIZE,
	    0, 1);
	nvrm_core_get_u64(ops, g, &info->numa_node, NVRM_P_NUMA_NODE, 0, 1);
	for (i = 0; i < NVRM_NCAPS; i++)
		nvrm_core_get_u64(ops, g, &info->caps[i],
		    NVRM_P_CAP_DMABUF + i, 0, 1);
	/* What the library derives from the backend: a channel releases and
	 * acquires GPU semaphores, an OS event wakes a CPU wait. */
	nvrm_core_avail(&info->lib_caps[NVRM_LIBCAP_SEMAPHORES],
	    ops->chan != NULL,
	    NVRM_S_DERIVED);
	nvrm_core_avail(&info->lib_caps[NVRM_LIBCAP_EVENTS], ops->event != NULL,
	    NVRM_S_DERIVED);

	rows = nvrm_family_rows(&nrows);
	nvrm_apply_family(info, rows, nrows);
	nvrm_apply_decorators(info, nvrm_decorator_table);
}
