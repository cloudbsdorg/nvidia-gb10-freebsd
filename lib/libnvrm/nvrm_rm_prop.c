/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_prop.c - the RM backend's GPU properties.
 */

#include <class/cla06c.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl2080/ctrl2080bios.h>
#include <ctrl/ctrl2080/ctrl2080bus.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include <nvmisc.h>
#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/* One entry of an NVXXXX_CTRL_XXX_INFO list, by itself so that a GPU that
 * rejects one index does not lose the others.  The three parameter blocks
 * (GPU, GR, FB) start with the list size followed by the list. */
static int
info_one(nvrm_gpu *g, NvU32 cmd, void *params, NvU32 size, NvU32 *list_size,
    NVXXXX_CTRL_XXX_INFO *entry, NvU32 index, uint64_t *out)
{
	NvU32 st;

	memset(params, 0, size);
	*list_size = 1;
	entry->index = index;
	st = nvrm_rm_control(g->be, g->subdevice, cmd, params, size);
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	*out = entry->data;
	return (0);
}

static int
info_one_gpu(nvrm_gpu *g, NvU32 index, uint64_t *out)
{
	NV2080_CTRL_GPU_GET_INFO_V2_PARAMS p;

	return (info_one(g, NV2080_CTRL_CMD_GPU_GET_INFO_V2, &p, sizeof(p),
	    &p.gpuInfoListSize, &p.gpuInfoList[0], index, out));
}

static int
info_one_gr(nvrm_gpu *g, NvU32 index, uint64_t *out)
{
	NV2080_CTRL_GR_GET_INFO_V2_PARAMS p;

	return (info_one(g, NV2080_CTRL_CMD_GR_GET_INFO_V2, &p, sizeof(p),
	    &p.grInfoListSize, &p.grInfoList[0], index, out));
}

static int
info_one_fb(nvrm_gpu *g, NvU32 index, uint64_t *out)
{
	NV2080_CTRL_FB_GET_INFO_V2_PARAMS p;

	return (info_one(g, NV2080_CTRL_CMD_FB_GET_INFO_V2, &p, sizeof(p),
	    &p.fbInfoListSize, &p.fbInfoList[0], index, out));
}

/* The framebuffer control reports its memory sizes in KiB. */
#define FB_BYTES_PER_KIB UINT64_C(1024)

enum fb_memory_index {
	FB_MEMORY_SIZE,
	FB_MEMORY_FREE,
	FB_MEMORY_FIELDS,
};

NvU32
nvrm_rm_fb_memory(nvrm_gpu *g, NvU32 size_index, uint64_t *free_kib,
    uint64_t *total_kib)
{
	NV2080_CTRL_FB_GET_INFO_V2_PARAMS p = { 0 };
	NvU32 status;

	p.fbInfoListSize = FB_MEMORY_FIELDS;
	p.fbInfoList[FB_MEMORY_SIZE].index = size_index;
	p.fbInfoList[FB_MEMORY_FREE].index = NV2080_CTRL_FB_INFO_INDEX_HEAP_FREE;
	status = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_FB_GET_INFO_V2, &p, sizeof(p));
	if (status == NV_OK) {
		*total_kib = p.fbInfoList[FB_MEMORY_SIZE].data;
		*free_kib = p.fbInfoList[FB_MEMORY_FREE].data;
	}
	return (status);
}

int
nvrm_rm_gpu_memory(nvrm_gpu *g, bool shared, uint64_t *free_bytes,
    uint64_t *total_bytes)
{
	uint64_t free_kib, total_kib;
	NvU32 status;

	if (shared)
		return (nvrm_rm_system_memory(free_bytes, total_bytes));
	status = nvrm_rm_fb_memory(g, NV2080_CTRL_FB_INFO_INDEX_HEAP_SIZE,
	    &free_kib, &total_kib);
	if (status == NV_ERR_NOT_SUPPORTED)
		return (NVRM_E_NOTSUP);
	if (status != NV_OK || total_kib == 0 || free_kib > total_kib)
		return (NVRM_E_IO);
	*free_bytes = free_kib * FB_BYTES_PER_KIB;
	*total_bytes = total_kib * FB_BYTES_PER_KIB;
	return (NVRM_OK);
}

static int
info_one_bios(nvrm_gpu *g, NvU32 index, uint64_t *out)
{
	NV2080_CTRL_BIOS_GET_INFO_V2_PARAMS p;

	return (info_one(g, NV2080_CTRL_CMD_BIOS_GET_INFO_V2, &p, sizeof(p),
	    &p.biosInfoListSize, &p.biosInfoList[0], index, out));
}

static int
card_value(nvrm_gpu *g, uint64_t v, uint64_t *out)
{
	if (!g->have_card)
		return (NVRM_R_OS_NOT_REPORTED);
	*out = v;
	return (0);
}

static int
pci_info(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	NV2080_CTRL_BUS_GET_PCI_INFO_PARAMS b;
	NvU32 st;

	memset(&b, 0, sizeof(b));
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_BUS_GET_PCI_INFO,
	    &b, sizeof(b));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	/* pciDeviceId and pciSubSystemId are assumed to have the layout of PCI
	 * config space (vendor in the low half, device in the high half).
	 * Only pciDeviceId can be checked: its two halves must equal the card
	 * list's vendor and device ids, and without a card record there is
	 * nothing to check against.  When the check fails or cannot be made
	 * the values are withheld, not reported under an unchecked assumption
	 * (the live run on a real driver confirms the subsystem half). */
	if (!g->have_card)
		return (NVRM_R_OS_NOT_REPORTED);
	if (pci_id_low(b.pciDeviceId) != g->card.pci_info.vendor_id ||
	    pci_id_high(b.pciDeviceId) != g->card.pci_info.device_id)
		return (NVRM_R_VALUE_UNUSABLE);
	if (p == NVRM_P_PCI_SUBSYSTEM_VENDOR)
		*out = pci_id_low(b.pciSubSystemId);
	else if (p == NVRM_P_PCI_SUBSYSTEM_DEVICE)
		*out = pci_id_high(b.pciSubSystemId);
	else
		*out = b.pciRevisionId;
	return (0);
}

static int
id_info(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS i;
	NvU32 st;

	memset(&i, 0, sizeof(i));
	i.gpuId = g->id;
	st = nvrm_rm_control(g->be, g->be->client,
	    NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2, &i, sizeof(i));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	if (p == NVRM_P_CAP_SOC) {
		*out = DRF_VAL(0000, _CTRL_GPU_ID_INFO, _SOC, i.gpuFlags);
		return (0);
	}
	if (i.numaId == NV0000_CTRL_NO_NUMA_NODE)
		return (NVRM_R_NO_NUMA);
	*out = (uint64_t)i.numaId;
	return (0);
}

/* PCI identity and the RM id. */
static int
prop_pci(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	switch (p) {
	case NVRM_P_PCI_DOMAIN:
		return (card_value(g, g->card.pci_info.domain, out));
	case NVRM_P_PCI_BUS:
		return (card_value(g, g->card.pci_info.bus, out));
	case NVRM_P_PCI_SLOT:
		return (card_value(g, g->card.pci_info.slot, out));
	case NVRM_P_PCI_FUNCTION:
		/* No RM control says it and the card list leaves it unset:
		 * it comes from the FreeBSD device of the same location. */
		if (!g->have_card)
			return (NVRM_R_OS_NOT_REPORTED);
		return (nvrm_rm_unit_function(g->be, &g->card.pci_info, out));
	case NVRM_P_PCI_VENDOR:
		return (card_value(g, g->card.pci_info.vendor_id, out));
	case NVRM_P_PCI_DEVICE:
		return (card_value(g, g->card.pci_info.device_id, out));
	case NVRM_P_PCI_SUBSYSTEM_VENDOR:
	case NVRM_P_PCI_SUBSYSTEM_DEVICE:
	case NVRM_P_PCI_REVISION:
		return (pci_info(g, p, out));
	default:	/* NVRM_P_RM_GPU_ID */
		*out = g->id;
		return (0);
	}
}

/* The gpu class: architecture, SM version, enabled units. */
static int
prop_gpu(nvrm_gpu *g, enum nvrm_prop p, uint32_t arg, uint64_t *out)
{
	NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS a;
	NV2080_CTRL_GR_GET_GPC_MASK_PARAMS gm;
	NV2080_CTRL_GR_GET_TPC_MASK_PARAMS tm;
	NvU32 st;

	switch (p) {
	case NVRM_P_ARCHITECTURE:
	case NVRM_P_IMPLEMENTATION:
		memset(&a, 0, sizeof(a));
		st = nvrm_rm_control(g->be, g->subdevice,
		    NV2080_CTRL_CMD_MC_GET_ARCH_INFO, &a, sizeof(a));
		if (st != NV_OK)
			return (nvrm_rm_status_reason(st));
		*out = p == NVRM_P_ARCHITECTURE ? a.architecture :
		    a.implementation;
		return (0);
	case NVRM_P_SM_VERSION:
		return (info_one_gr(g, NV2080_CTRL_GR_INFO_INDEX_SM_VERSION,
		    out));
	case NVRM_P_SM_PER_TPC:
		return (info_one_gr(g,
		    NV2080_CTRL_GR_INFO_INDEX_LITTER_NUM_SM_PER_TPC, out));
	case NVRM_P_GPC_MASK:
		memset(&gm, 0, sizeof(gm));
		st = nvrm_rm_control(g->be, g->subdevice,
		    NV2080_CTRL_CMD_GR_GET_GPC_MASK, &gm, sizeof(gm));
		if (st != NV_OK)
			return (nvrm_rm_status_reason(st));
		*out = gm.gpcMask;
		return (0);
	default:	/* NVRM_P_TPC_MASK */
		memset(&tm, 0, sizeof(tm));
		tm.gpcId = arg;
		st = nvrm_rm_control(g->be, g->subdevice,
		    NV2080_CTRL_CMD_GR_GET_TPC_MASK, &tm, sizeof(tm));
		if (st != NV_OK)
			return (nvrm_rm_status_reason(st));
		*out = tm.tpcMask;
		return (0);
	}
}

/* Memory: sizes, the largest page, the NUMA node. */
static int
prop_memory(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	NV2080_CTRL_GPU_GET_MAX_SUPPORTED_PAGE_SIZE_PARAMS ps;
	NvU32 st;

	switch (p) {
	case NVRM_P_VRAM_KB:
		return (info_one_fb(g, NV2080_CTRL_FB_INFO_INDEX_RAM_SIZE,
		    out));
	case NVRM_P_BAR1_KB:
		return (info_one_fb(g, NV2080_CTRL_FB_INFO_INDEX_BAR1_SIZE,
		    out));
	case NVRM_P_MAX_PAGE_SIZE:
		memset(&ps, 0, sizeof(ps));
		st = nvrm_rm_control(g->be, g->subdevice,
		    NV2080_CTRL_CMD_GPU_GET_MAX_SUPPORTED_PAGE_SIZE, &ps,
		    sizeof(ps));
		if (st != NV_OK)
			return (nvrm_rm_status_reason(st));
		*out = ps.maxSupportedPageSize;
		return (0);
	default:	/* NVRM_P_NUMA_NODE */
		return (id_info(g, p, out));
	}
}

/* The engine: the warps of a multiprocessor, and the video memory. */
static int
prop_engine(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	if (p == NVRM_P_MAX_WARPS_PER_MP)
		return (info_one_gr(g,
		    NV2080_CTRL_GR_INFO_INDEX_MAX_WARPS_PER_SM, out));
	if (p == NVRM_P_VRAM_HEAP)
		return (info_one_fb(g, NV2080_CTRL_FB_INFO_INDEX_HEAP_SIZE,
		    out));
	return (info_one_fb(g, NV2080_CTRL_FB_INFO_INDEX_HEAP_FREE, out));
}

/* GPU info index behind each capability flag that has one. */
static const NvU32 cap_gpu_index[] = {
	[NVRM_P_CAP_DMABUF - NVRM_P_CAP_DMABUF] =
	    NV2080_CTRL_GPU_INFO_INDEX_DMABUF_CAPABILITY,
	[NVRM_P_CAP_ATS - NVRM_P_CAP_DMABUF] =
	    NV2080_CTRL_GPU_INFO_INDEX_GPU_ATS_CAPABILITY,
	[NVRM_P_CAP_SELF_HOSTED - NVRM_P_CAP_DMABUF] =
	    NV2080_CTRL_GPU_INFO_INDEX_GPU_SELF_HOSTED_CAPABILITY,
	[NVRM_P_CAP_DISPLAY - NVRM_P_CAP_DMABUF] =
	    NV2080_CTRL_GPU_INFO_INDEX_DISPLAY_ENABLED,
};

/* Capability flags: the RM's yes or no, the OS layer's sysctl. */
static int
prop_cap(nvrm_gpu *g, enum nvrm_prop p, uint64_t *out)
{
	uint64_t v = 0;
	int r;

	if (p == NVRM_P_CAP_SOC)
		return (id_info(g, p, out));
	if (p == NVRM_P_CAP_OS_DEVICE_WC) {
		if (g->be->wc_reason != NVRM_R_NONE)
			return (g->be->wc_reason);
		*out = g->be->wc;
		return (0);
	}
	if (p == NVRM_P_CAP_COHERENT_MEMORY) {
		r = info_one_gpu(g,
		    NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE, &v);
		v = v != NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE_NONE;
	} else
		r = info_one_gpu(g, cap_gpu_index[p - NVRM_P_CAP_DMABUF], &v);
	if (r == 0)
		*out = v != 0;
	return (r);
}

int
nvrm_rm_gpu_u64(nvrm_gpu *g, enum nvrm_prop p, uint32_t arg, uint64_t *out)
{
	if (p <= NVRM_P_RM_GPU_ID)
		return (prop_pci(g, p, out));
	if (p <= NVRM_P_TPC_MASK)
		return (prop_gpu(g, p, arg, out));
	if (p <= NVRM_P_NUMA_NODE)
		return (prop_memory(g, p, out));
	if (p <= NVRM_P_VRAM_FREE)
		return (prop_engine(g, p, out));
	if (p <= NVRM_P_CAP_OS_DEVICE_WC)
		return (prop_cap(g, p, out));
	return (NVRM_R_BACKEND_NONE);
}

static int
rm_gpu_vbios(nvrm_gpu *g, char *buf, size_t len)
{
	uint64_t revision, oem;
	int r;

	r = info_one_bios(g, NV2080_CTRL_BIOS_INFO_INDEX_REVISION, &revision);
	if (r != 0)
		return (r);
	r = info_one_bios(g, NV2080_CTRL_BIOS_INFO_INDEX_OEM_REVISION, &oem);
	if (r != 0)
		return (r);
	snprintf(buf, len, "%02x.%02x.%02x.%02x.%02x",
	    bios_rev_byte(revision, 0), bios_rev_byte(revision, 1),
	    bios_rev_byte(revision, 2), bios_rev_byte(revision, 3),
	    (unsigned)(oem & BIOS_REV_BYTE_MASK));
	return (0);
}

static int
rm_gpu_gsp(nvrm_gpu *g, char *buf, size_t len)
{
	NV2080_CTRL_GSP_GET_FEATURES_PARAMS gsp;
	NvU32 st;

	memset(&gsp, 0, sizeof(gsp));
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_GSP_GET_FEATURES, &gsp, sizeof(gsp));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	if (!gsp.bValid)
		return (NVRM_R_RM_UNSUPPORTED);
	gsp.firmwareVersion[sizeof(gsp.firmwareVersion) - 1] = 0;
	snprintf(buf, len, "%s", (const char *)gsp.firmwareVersion);
	return (0);
}

/* The marketing name of the GPU. */
static int
rm_gpu_name(nvrm_gpu *g, char *buf, size_t len)
{
	NV2080_CTRL_GPU_GET_NAME_STRING_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.gpuNameStringFlags =
	    NV2080_CTRL_GPU_GET_NAME_STRING_FLAGS_TYPE_ASCII;
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_GPU_GET_NAME_STRING, &p, sizeof(p));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	p.gpuNameString.ascii[sizeof(p.gpuNameString.ascii) - 1] = '\0';
	if (p.gpuNameString.ascii[0] == '\0')
		return (NVRM_R_RM_FAILED);
	snprintf(buf, len, "%s", (const char *)p.gpuNameString.ascii);
	return (0);
}

int
nvrm_rm_gpu_str(nvrm_gpu *g, enum nvrm_sprop p, char *buf, size_t len)
{
	NV2080_CTRL_GPU_GET_GID_INFO_PARAMS gid;
	NvU32 st;

	buf[0] = '\0';
	if (p == NVRM_SP_VBIOS)
		return (rm_gpu_vbios(g, buf, len));
	if (p == NVRM_SP_GSP_FIRMWARE)
		return (rm_gpu_gsp(g, buf, len));
	if (p == NVRM_SP_DEVICE_NAME)
		return (rm_gpu_name(g, buf, len));
	if (p != NVRM_SP_UUID)
		return (NVRM_R_BACKEND_NONE);
	memset(&gid, 0, sizeof(gid));
	gid.flags = DRF_DEF(2080_GPU_CMD, _GPU_GET_GID_FLAGS, _FORMAT, _ASCII) |
	    DRF_DEF(2080_GPU_CMD, _GPU_GET_GID_FLAGS, _TYPE, _SHA1);
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_GPU_GET_GID_INFO,
	    &gid, sizeof(gid));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	gid.data[sizeof(gid.data) - 1] = 0;
	snprintf(buf, len, "%s", (const char *)gid.data);
	return (0);
}
