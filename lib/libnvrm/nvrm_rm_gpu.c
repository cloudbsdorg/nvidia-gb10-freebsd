/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_gpu.c - the RM backend's GPU list, open and close.
 */
#include <sys/ioctl.h>

#include <errno.h>
#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <class/cl0080.h>
#include <class/cl2080.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

_Static_assert(NVRM_RM_DEVICE_INSTANCE_COUNT == NV_MAX_DEVICES,
    "the published RM device instance range must match nvlimits.h");

int
nvrm_rm_list_gpus(nvrm_backend *be, uint32_t *ids, unsigned max, unsigned *n,
    char *err, size_t errlen)
{
	nv_ioctl_xfer_t xfer;
	NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS probed;
	NV0000_CTRL_GPU_ATTACH_IDS_PARAMS attach;
	NvU32 attach_ids[NV_MAX_DEVICES];
	unsigned i, nattach;
	NvU32 st;

	*n = 0;
	/* Card list: PCI location and the ids the OS layer attached. */
	memset(be->cards, 0, sizeof(be->cards));
	memset(&xfer, 0, sizeof(xfer));
	xfer.cmd = NV_ESC_CARD_INFO;
	xfer.size = sizeof(be->cards);
	xfer.ptr = NV_PTR_TO_NvP64(be->cards);
	if (SYS->ioctl(be->fd, IOC_XFER, &xfer) != 0) {
		snprintf(err, errlen, "NV_ESC_CARD_INFO failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	nattach = 0;
	for (i = 0; i < NV_MAX_DEVICES; i++)
		if (be->cards[i].valid)
			attach_ids[nattach++] = be->cards[i].gpu_id;
	if (nattach == 0)
		return (NVRM_OK);	/* the core reports "no GPU" */
	if (SYS->ioctl(be->fd, IOC_ATTACH(nattach), attach_ids) != 0) {
		snprintf(err, errlen, "NV_ESC_ATTACH_GPUS_TO_FD failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}

	/* The RM's own list of probed GPUs, then attach them in the RM. */
	memset(&probed, 0, sizeof(probed));
	st = nvrm_rm_control(be, be->client, NV0000_CTRL_CMD_GPU_GET_PROBED_IDS,
	    &probed, sizeof(probed));
	if (st != NV_OK) {
		snprintf(err, errlen, "NV0000_CTRL_CMD_GPU_GET_PROBED_IDS "
		    "failed (status 0x%x)", (unsigned)st);
		return (NVRM_E_IO);
	}
	memset(&attach, 0, sizeof(attach));
	for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
		attach.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
	/* max is at most NVRM_MAX_GPUS, which is the RM's own limit */
	_Static_assert(NVRM_MAX_GPUS <= NV0000_CTRL_GPU_MAX_PROBED_GPUS,
	    "the probed list must hold every GPU the library can");
	for (i = 0; *n < max &&
	    probed.gpuIds[i] != NV0000_CTRL_GPU_INVALID_ID; i++) {
		attach.gpuIds[i] = probed.gpuIds[i];
		ids[(*n)++] = probed.gpuIds[i];
	}
	st = nvrm_rm_control(be, be->client, NV0000_CTRL_CMD_GPU_ATTACH_IDS,
	    &attach, sizeof(attach));
	if (st != NV_OK) {
		snprintf(err, errlen, "NV0000_CTRL_CMD_GPU_ATTACH_IDS failed "
		    "(status 0x%x, GPU id 0x%x)", (unsigned)st,
		    (unsigned)attach.failedId);
		return (NVRM_E_IO);
	}
	return (NVRM_OK);
}

int
nvrm_rm_gpu_open(nvrm_backend *be, uint32_t id, nvrm_gpu **gpup, char *err,
    size_t errlen)
{
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info;
	NV0080_ALLOC_PARAMETERS dp;
	NV2080_ALLOC_PARAMETERS sp;
	nvrm_gpu *g;
	NvU32 st;
	unsigned i;

	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	g->be = be;
	g->id = id;
	for (i = 0; i < NV_MAX_DEVICES; i++)
		if (be->cards[i].valid && be->cards[i].gpu_id == id) {
			g->card = be->cards[i];
			g->have_card = 1;
		}

	memset(&info, 0, sizeof(info));
	info.gpuId = id;
	st = nvrm_rm_control(be, be->client, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2,
	    &info, sizeof(info));
	if (st != NV_OK) {
		snprintf(err, errlen, "NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2 "
		    "failed for GPU id 0x%x (status 0x%x)", (unsigned)id,
		    (unsigned)st);
		free(g);
		return (NVRM_E_IO);
	}
	g->device_instance = info.deviceInstance;
	memset(&dp, 0, sizeof(dp));
	dp.deviceId = g->device_instance;
	g->device = nvrm_rm_new_handle(be);
	st = nvrm_rm_alloc(be, be->client, &g->device, NV01_DEVICE_0, &dp,
	    sizeof(dp));
	if (st != NV_OK) {
		snprintf(err, errlen, "NV01_DEVICE_0 allocation failed for "
		    "GPU id 0x%x (status 0x%x)", (unsigned)id, (unsigned)st);
		free(g);
		return (NVRM_E_IO);
	}
	memset(&sp, 0, sizeof(sp));
	sp.subDeviceId = info.subDeviceInstance;
	g->subdevice = nvrm_rm_new_handle(be);
	st = nvrm_rm_alloc(be, g->device, &g->subdevice, NV20_SUBDEVICE_0, &sp,
	    sizeof(sp));
	if (st != NV_OK) {
		snprintf(err, errlen, "NV20_SUBDEVICE_0 allocation failed for "
		    "GPU id 0x%x (status 0x%x)", (unsigned)id, (unsigned)st);
		nvrm_rm_free(be, be->client, g->device);
		free(g);
		return (NVRM_E_IO);
	}
	*gpup = g;
	return (NVRM_OK);
}

bool
nvrm_rm_gpu_device_instance(const nvrm_gpu *g, uint32_t *instance)
{
	/* Every enumerated device holds an opened GPU, and the public accessor
	 * refuses a NULL output. */
	*instance = g->device_instance;
	return (true);
}

void
nvrm_rm_gpu_close(nvrm_gpu *g)
{
	if (nvrm_rm_owner(g->be)) {
		nvrm_rm_free(g->be, g->device, g->subdevice);
		nvrm_rm_free(g->be, g->be->client, g->device);
	}
	free(g);
}
