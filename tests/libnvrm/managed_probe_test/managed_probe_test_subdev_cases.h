/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_test_subdev_cases.h - the second-subdevice steps on a scripted
 * RM.  Included by managed_probe_test.c; not a file of its own.
 *
 * The scripted answers are HAND-WRITTEN, like the scripted node's.
 */

#include <class/cl90f1.h>

enum { RM_FD = 1100 };
#define RM_CLIENT	0xc1d00001u

/* What the scripted RM does wrong, the step that has to fail on it, and what
 * the step says: one list, so that no fault is without its check. */
#define RM_FAULTS(X)							\
	X(RM_NO_OPEN, "subdev_open", "open(2) of /dev/nvidiactl failed, "	\
	    "errno 6")							\
	X(RM_VERSION_REFUSED, "subdev_open", "the version check: "	\
	    "ioctl(2) failed, errno 22")				\
	X(RM_VERSION_OTHER, "subdev_open", "the version check: "	\
	    "rmStatus 0x6a")						\
	X(RM_NO_CLIENT, "subdev_open", "an RM client: rmStatus 0xffff") \
	X(RM_ATTACH_FAILS, "subdev_open", "the GPU of the client: "	\
	    "ioctl(2) failed, errno 22")				\
	X(RM_ATTACH_REFUSED, "subdev_open", "the GPU of the client: "	\
	    "rmStatus 0xffff")						\
	X(RM_NO_DEVICE, "subdev_open", "a device: rmStatus 0xffff")	\
	X(RM_NO_FIRST, "subdev_first", "rmStatus 0xffff")		\
	X(RM_SECOND_GIVEN, "subdev_second", "rmStatus 0x1a): rmStatus 0") \
	X(RM_SECOND_OTHER, "subdev_second", "rmStatus 0xffff")		\
	X(RM_SECOND_IO, "subdev_second", "errno 5")			\
	X(RM_FREE_REFUSED, "subdev_close", "rmStatus 0xffff")

#define RM_FAULT_NAME(name, step, text)	name,
enum rm_fault { RM_GOOD, RM_FAULTS(RM_FAULT_NAME) };

/* The calls that lead to a device, in order. */
enum { RMS_CALLS_MAX = 16 };

typedef struct rms_call {
	unsigned long	cmd;
	NvU32		what;		/* the class, the control, or 0 */
} rms_call;

static struct rm_script {
	enum rm_fault	fault;
	int		held;		/* descriptors not closed */
	int		opens;		/* asked for */
	unsigned	subdevices;	/* asked for */
	NvHandle	device;
	int		client;		/* 1 while the RM client lives */
	unsigned	ncalls;
	rms_call	calls[RMS_CALLS_MAX];
} rms;

static int
rms_open(const char *path, int flags)
{
	rms.opens++;
	CHECK(strcmp(path, NVRM_CTL_PATH) == 0);
	CHECK(flags == (O_RDWR | O_CLOEXEC));
	if (rms.fault == RM_NO_OPEN) {
		errno = ENXIO;
		return (-1);
	}
	rms.held++;
	return (RM_FD);
}

static int
rms_close(int fd)
{
	CHECK(fd == RM_FD);
	rms.held--;
	return (0);
}

static NvU32
rms_subdevice(const NVOS21_PARAMETERS *p)
{
	CHECK(p->hObjectParent == rms.device);
	if (++rms.subdevices == 1)
		return (rms.fault == RM_NO_FIRST ? NV_ERR_GENERIC : NV_OK);
	if (rms.fault == RM_SECOND_GIVEN)
		return (NV_OK);
	return (rms.fault == RM_SECOND_OTHER ? NV_ERR_GENERIC :
	    NV_ERR_INSUFFICIENT_RESOURCES);
}

/* Keep a call, up to the allocation of the device. */
static void
rms_keep(unsigned long cmd, NvU32 what)
{
	if (rms.device != 0 || rms.ncalls == RMS_CALLS_MAX)
		return;
	rms.calls[rms.ncalls++] = (rms_call){ .cmd = cmd, .what = what };
}

static int
rms_alloc(NVOS21_PARAMETERS *p)
{
	p->status = NV_OK;
	rms_keep(IOC_RM_ALLOC, p->hClass);
	if (p->hClass == NV01_ROOT) {
		if (rms.fault == RM_NO_CLIENT) {
			p->status = NV_ERR_GENERIC;
			return (0);
		}
		p->hObjectNew = RM_CLIENT;
		rms.client = 1;
	} else if (p->hClass == NV01_DEVICE_0) {
		CHECK(p->hObjectParent == RM_CLIENT);
		rms.device = p->hObjectNew;
		if (rms.fault == RM_NO_DEVICE)
			p->status = NV_ERR_GENERIC;
	} else if (p->hClass == FERMI_VASPACE_A) {
		p->status = NV_ERR_GENERIC;	/* ends the library's open */
	} else {
		CHECK(p->hClass == NV20_SUBDEVICE_0);
		if (rms.fault == RM_SECOND_IO && rms.subdevices == 1) {
			errno = EIO;
			return (-1);
		}
		p->status = rms_subdevice(p);
	}
	return (0);
}

static int
rms_version(nv_ioctl_rm_api_version_t *v)
{
	/* the library asks for the RM's version too, only to tell it */
	if (v->cmd == NV_RM_API_VERSION_CMD_STRICT)
		rms_keep(IOC_CHECK_VERSION, 0);
	if (rms.fault == RM_VERSION_REFUSED) {
		errno = EINVAL;
		return (-1);
	}
	v->reply = rms.fault == RM_VERSION_OTHER ?
	    NV_RM_API_VERSION_REPLY_UNRECOGNIZED :
	    NV_RM_API_VERSION_REPLY_RECOGNIZED;
	return (0);
}

static int
rms_ioctl(int fd, unsigned long cmd, void *arg)
{
	CHECK(fd == RM_FD);
	if (cmd == IOC_CHECK_VERSION) {
		return (rms_version(arg));
	} else if (cmd == IOC_ATTACH(1)) {
		rms_keep(cmd, 0);
		if (rms.fault == RM_ATTACH_FAILS) {
			errno = EINVAL;
			return (-1);
		}
	} else if (cmd == IOC_RM_ALLOC) {
		return (rms_alloc(arg));
	} else if (cmd == IOC_RM_CONTROL) {
		rms_keep(cmd, ((NVOS54_PARAMETERS *)arg)->cmd);
		((NVOS54_PARAMETERS *)arg)->status =
		    rms.fault == RM_ATTACH_REFUSED ? NV_ERR_GENERIC : NV_OK;
	} else {
		CHECK(cmd == IOC_RM_FREE);
		CHECK(((NVOS00_PARAMETERS *)arg)->hObjectOld == RM_CLIENT);
		rms.client = 0;
		((NVOS00_PARAMETERS *)arg)->status =
		    rms.fault == RM_FREE_REFUSED ? NV_ERR_GENERIC : NV_OK;
	}
	return (0);
}

/* A host without the driver's sysctls and nodes. */
static int
rms_sysctl(const char *name, void *old, size_t *oldlen)
{
	(void)name;
	(void)old;
	(void)oldlen;
	errno = ENOENT;
	return (-1);
}

static int
rms_access(const char *path)
{
	(void)path;
	errno = ENOENT;
	return (-1);
}

static const nvrm_rm_sys scripted_rm = {
	.open = rms_open, .close = rms_close, .ioctl = rms_ioctl,
	.sysctlbyname = rms_sysctl, .access = rms_access,
};

/* The steps alone, on a GPU of the fake backend. */
static void
run_subdev(enum rm_fault fault)
{
	nvrm_ctx *ctx = NULL;
	char err[NVRM_MANAGED_ERRLEN];

	start();
	CHECK(nvrm_enumerate(&ctx, NULL, err, sizeof(err)) == NVRM_OK);
	if (ctx == NULL)
		return;
	rms = (struct rm_script){ .fault = fault };
	nvrm_rm_set_sys(&scripted_rm);
	subdev_run(nvrm_device_get(ctx, 0));
	nvrm_rm_set_sys(NULL);
	nvrm_close(ctx);
	CHECK(rms.held == 0);
	CHECK(rms.client == 0);
}

static void
test_subdev_good(void)
{
	run_subdev(RM_GOOD);
	CHECK(probe_fails == 0);
	CHECK(rms.subdevices == 2);
	CHECK(step_says("subdev_open", "pass", "rmStatus 0"));
	CHECK(step_says("subdev_first", "pass", "rmStatus 0"));
	CHECK(step_says("subdev_second", "pass", "): rmStatus 0x1a"));
	CHECK(step_says("subdev_close", "pass", "rmStatus 0"));
}

static void
subdev_fails(enum rm_fault fault, const char *step, const char *text)
{
	run_subdev(fault);
	CHECK(probe_fails > 0);
	CHECK(step_says(step, "fail", text));
}

#define RM_FAULT_CHECK(name, step, text)	subdev_fails(name, step, text);

static void
test_subdev_faults(void)
{
	RM_FAULTS(RM_FAULT_CHECK)
	run_subdev(RM_NO_OPEN);
	CHECK(step_says("subdev_second", "fail", "not reached"));
}

/* The probe reaches its device by the calls the library's own client makes, in
 * the same order: the status it records is then the one the library would
 * meet. */
static void
test_subdev_as_library(void)
{
	nvrm_gpu g = { .id = 1 };
	nvrm_open_cfg cfg = { 0 };
	nvrm_bclient *bc = NULL;
	nvrm_vainfo va;
	char err[NVRM_MANAGED_ERRLEN];
	struct rm_script probe;

	run_subdev(RM_GOOD);
	probe = rms;
	rms = (struct rm_script){ .fault = RM_GOOD };
	nvrm_rm_set_sys(&scripted_rm);
	CHECK(nvrm_rm_mem_ops.client_open(NULL, &g, &cfg, &bc, &va, err,
	    sizeof(err)) != NVRM_OK);
	nvrm_rm_set_sys(NULL);
	CHECK(rms.device != 0);
	CHECK(probe.ncalls > 1);
	CHECK(probe.ncalls == rms.ncalls);
	CHECK(memcmp(probe.calls, rms.calls, sizeof(rms.calls)) == 0);
}

/* A GPU whose id the library does not know: the RM is not asked at all. */
static void
test_subdev_no_id(void)
{
	subdev_ctx c = { .be = { .fd = -1 },
	    .id_reason = NVRM_R_RM_FAILED };

	start();
	rms = (struct rm_script){ .fault = RM_GOOD };
	nvrm_rm_set_sys(&scripted_rm);
	seq_run(subdev_seq, PROBE_NSTEPS(subdev_seq), &c);
	nvrm_rm_set_sys(NULL);
	CHECK(rms.opens == 0);
	CHECK(step_says("subdev_open", "fail", "not known: "));
	CHECK(step_says("subdev_open", "fail",
	    nvrm_reason_text(NVRM_R_RM_FAILED)));
	CHECK(step_says("subdev_close", "fail", "not reached"));
}
