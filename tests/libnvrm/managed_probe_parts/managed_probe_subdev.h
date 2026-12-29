/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_subdev.h - what the RM answers when a device that has a
 * subdevice is asked for a second one.  The library never asks (it uses the
 * client's own), and rests on the refusal being NV_ERR_INSUFFICIENT_RESOURCES,
 * so it is asked here on a control descriptor and an RM client of the probe's
 * own.  Included by managed_probe.c; not a file of its own.
 *
 * The calls are the library's (nvrm_rm_call.c, compiled into the probe), with
 * its table of system calls, which the test scripts.
 */
#include <class/cl0080.h>
#include <class/cl2080.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>

#include "nvrm_rm_priv.h"

typedef struct subdev_ctx {
	nvrm_backend	be;		/* fd is -1 when it is not open */
	int		id_reason;	/* enum nvrm_reason: why gpu_id is unknown */
	uint32_t	gpu_id;		/* the RM's */
	NvHandle	device;
} subdev_ctx;

/* The line of an RM call: its status, or the errno of the system call. */
static int
subdev_line(int ok, const char *name, const char *what, NvU32 st)
{
	int e = errno;

	if (st == IOCTL_FAILED)
		return (probe_line(ok, name, "%s: ioctl(2) failed, errno %d "
		    "(%s)", what, e, strerror(e)));
	return (probe_line(ok, name, "%s: rmStatus %#x", what, (unsigned)st));
}

/* The version check, which the library makes first on a new descriptor too. */
static NvU32
subdev_version(const subdev_ctx *c)
{
	nv_ioctl_rm_api_version_t v = { .cmd = NV_RM_API_VERSION_CMD_STRICT };

	(void)snprintf(v.versionString, sizeof(v.versionString), "%s",
	    NVRM_RM_VERSION);
	if (nvrm_rm_get_sys()->ioctl(c->be.fd, IOC_CHECK_VERSION, &v) != 0)
		return (IOCTL_FAILED);
	return (v.reply == NV_RM_API_VERSION_REPLY_RECOGNIZED ? NV_OK :
	    NV_ERR_LIB_RM_VERSION_MISMATCH);
}

/* The GPU on the descriptor and on the client, as the library attaches it. */
static NvU32
subdev_attach(subdev_ctx *c, NvU32 *instance)
{
	NV0000_CTRL_GPU_ATTACH_IDS_PARAMS a;
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info = { .gpuId = c->gpu_id };
	NvU32 ids[1] = { c->gpu_id };
	NvU32 st;
	unsigned i;

	if (nvrm_rm_get_sys()->ioctl(c->be.fd, IOC_ATTACH(1), ids) != 0)
		return (IOCTL_FAILED);
	memset(&a, 0, sizeof(a));
	for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
		a.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
	a.gpuIds[0] = c->gpu_id;
	st = nvrm_rm_control(&c->be, c->be.client,
	    NV0000_CTRL_CMD_GPU_ATTACH_IDS, &a, sizeof(a));
	if (st == NV_OK)
		st = nvrm_rm_control(&c->be, c->be.client,
		    NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2, &info, sizeof(info));
	*instance = info.deviceInstance;
	return (st);
}

static int
subdev_step_subdev_open(void *v, const char *name)
{
	NV0080_ALLOC_PARAMETERS dp = { 0 };
	subdev_ctx *c = v;
	NvHandle client = 0;
	NvU32 st;
	int e;

	if (c->id_reason != NVRM_R_NONE)
		return (probe_line(0, name, "the RM's id of the GPU is not "
		    "known: %s", nvrm_reason_text(c->id_reason)));
	c->be.fd = nvrm_rm_get_sys()->open(NVRM_CTL_PATH, O_RDWR | O_CLOEXEC);
	e = errno;
	if (c->be.fd < 0)
		return (probe_line(0, name, "open(2) of %s failed, errno %d "
		    "(%s)", NVRM_CTL_PATH, e, strerror(e)));
	st = subdev_version(c);
	if (st != NV_OK)
		return (subdev_line(0, name, "the version check", st));
	st = nvrm_rm_alloc(&c->be, 0, &client, NV01_ROOT, NULL, 0);
	if (st != NV_OK)
		return (subdev_line(0, name, "an RM client", st));
	c->be.client = client;
	st = subdev_attach(c, &dp.deviceId);
	if (st != NV_OK)
		return (subdev_line(0, name, "the GPU of the client", st));
	c->device = nvrm_rm_new_handle(&c->be);
	st = nvrm_rm_alloc(&c->be, c->be.client, &c->device, NV01_DEVICE_0,
	    &dp, sizeof(dp));
	return (subdev_line(st == NV_OK, name, "an RM client and a device",
	    st));
}

/* Ask for the subdevice of instance 0. */
static NvU32
subdev_ask(subdev_ctx *c, NvHandle *h)
{
	NV2080_ALLOC_PARAMETERS sp = { .subDeviceId = 0 };

	*h = nvrm_rm_new_handle(&c->be);
	return (nvrm_rm_alloc(&c->be, c->device, h, NV20_SUBDEVICE_0, &sp,
	    sizeof(sp)));
}

static int
subdev_step_subdev_first(void *v, const char *name)
{
	NvHandle h;
	NvU32 st = subdev_ask(v, &h);

	return (subdev_line(st == NV_OK, name, "a subdevice", st));
}

/* Any other answer than this refusal is a failure, a refusal with another
 * status too: the scripted RMs of the tests give this one. */
static int
subdev_step_subdev_second(void *v, const char *name)
{
	NvHandle h;
	NvU32 st = subdev_ask(v, &h);

	return (subdev_line(st == NV_ERR_INSUFFICIENT_RESOURCES, name,
	    "a second subdevice of the same device (expected: refused, "
	    "rmStatus 0x1a)", st));
}

/* The client goes, and every object under it. */
static int
subdev_step_subdev_close(void *v, const char *name)
{
	subdev_ctx *c = v;
	NvU32 st = NV_OK;

	if (c->be.fd < 0)
		return (probe_line(0, name, "not reached"));
	if (c->be.client != 0)
		st = nvrm_rm_free(&c->be, 0, c->be.client);
	(void)nvrm_rm_get_sys()->close(c->be.fd);
	return (subdev_line(st == NV_OK, name, "free the RM client", st));
}

static const probe_seq subdev_seq[] = {
	PROBE_STEP(subdev, subdev_open),
	PROBE_STEP(subdev, subdev_first),
	PROBE_STEP(subdev, subdev_second),
	PROBE_RELEASE(subdev, subdev_close),
};

static void
subdev_run(const nvrm_device *dev)
{
	const nvrm_u64 *id = &nvrm_device_info_get(dev)->rm_gpu_id;
	subdev_ctx c = { .be = { .fd = -1 }, .gpu_id = (uint32_t)id->value,
	    .id_reason = id->reason };

	seq_run(subdev_seq, PROBE_NSTEPS(subdev_seq), &c);
}
