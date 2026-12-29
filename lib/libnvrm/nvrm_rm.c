/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm.c - the RM backend: class list, limit and operations table.
 */
#include <sys/ioctl.h>

#include <class/cla06c.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>

#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/* The class list of the device: the RM's answer to the class-list control.
 * The storage is the caller's (it says how much room it has); the list
 * itself is the RM's own, and the control holds at most
 * NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE classes (NVIDIA's number).  An RM that
 * claims more is refused, never cut: the answer cannot be trusted and the
 * classes past the cut would be missing ones. */
static int
rm_gpu_classes(nvrm_gpu *g, uint32_t *list, unsigned max, unsigned *n)
{
	NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS c;
	NvU32 st;
	unsigned i, lim;

	memset(&c, 0, sizeof(c));
	st = nvrm_rm_control(g->be, g->device,
	    NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2,
	    &c, sizeof(c));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	if (c.numClasses > NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE)
		return (NVRM_R_VALUE_UNUSABLE);
	lim = max < NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE ? max :
	    NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE;
	*n = 0;
	for (i = 0; i < c.numClasses && i < lim; i++)
		list[(*n)++] = c.classList[i];
	return (0);
}

/* Descriptors: rights and the escape allow list.  After this the process may
 * enter capability mode and keep querying through the same descriptor. */
/* The zcull information of the graphics engine. */
static int
rm_gpu_zcull(nvrm_gpu *g, nvrm_zcull_info *out)
{
	NV2080_CTRL_GR_GET_ZCULL_INFO_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_GR_GET_ZCULL_INFO, &p, sizeof(p));
	if (st != NV_OK)
		return (nvrm_rm_status_reason(st));
	out->width_align_pixels = p.widthAlignPixels;
	out->height_align_pixels = p.heightAlignPixels;
	out->aliquot_total = p.aliquotTotal;
	out->region_multiplier = p.zcullRegionByteMultiplier;
	out->region_header_bytes = p.zcullRegionHeaderSize;
	out->subregion_header_bytes = p.zcullSubregionHeaderSize;
	return (0);
}

/* The host's cache line size, read when the backend opened. */
static int
rm_host_atom_size(nvrm_gpu *g, uint64_t *out)
{
	*out = g->be->atom_size;
	return (0);
}

static int
rm_limit(nvrm_backend *be, int allow_alloc)
{
	static const unsigned long full[] = {
		IOC_RM_ALLOC, IOC_RM_CONTROL, IOC_RM_FREE
	};
	static const unsigned long query[] = { IOC_RM_CONTROL, IOC_RM_FREE };

	/* The default keeps only the controls and the frees; allocation needs
	 * the caller's explicit request.  No mapping right is ever granted:
	 * the device descriptor does not map memory (CPU mapping goes through descriptors a
	 * later step opens before the limit). */
	if (!allow_alloc)
		return (nvrm_cap_limit_fd(be->fd, query, 2));
	return (nvrm_cap_limit_fd(be->fd, full, 3));
}

/* CPD-OFF -- the backend operations table: one entry per operation, the same shape in every backend */
const nvrm_backend_ops nvrm_backend_rm_ops = {
	.name = "rm",
	.score = 100,
	.probe = nvrm_rm_probe,
	.open = nvrm_rm_open,
	.close = nvrm_rm_close,
	.running_version = nvrm_rm_backend_running_version,
	.driver_version = nvrm_rm_driver_version,
	.rm_api_version = nvrm_rm_backend_api_version,
	.list_gpus = nvrm_rm_list_gpus,
	.gpu_open = nvrm_rm_gpu_open,
	.gpu_close = nvrm_rm_gpu_close,
	.gpu_u64 = nvrm_rm_gpu_u64,
	.gpu_str = nvrm_rm_gpu_str,
	.gpu_classes = rm_gpu_classes,
	.gpu_zcull = rm_gpu_zcull,
	.host_atom_size = rm_host_atom_size,
	.limit = rm_limit,
	.gpu_monitor = nvrm_rm_gpu_monitor,
	.gpu_memory = nvrm_rm_gpu_memory,
	.gpu_processes = nvrm_rm_gpu_processes,
	.mem = &nvrm_rm_mem_ops,
	.chan = &nvrm_rm_chan_ops,
	.gpu_rm_instance = nvrm_rm_gpu_device_instance,
};
/* CPD-ON */
