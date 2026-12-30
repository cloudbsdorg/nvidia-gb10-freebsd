/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test_script.h - the scripted UVM node and the scripted RM of
 * managed_rm_test.  Included by managed_rm_test.c, in order; not a file of
 * its own.
 */

#define FIRST_FD	100
#define MAX_FD		8
#define RM_FD		7
#define H_CLIENT	0xc1d00001u
#define H_DEVICE	0xd1a00001u
#define H_VASPACE	0xd1a00002u
#define H_CHANNEL	0xd1a00033u
#define H_SUBDEV	0xd1a00100u
#define H_USERMODE	0xd1a00200u	/* made with the client's first channel */

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

#include <class/clc561.h>	/* AMPERE_USERMODE_A */

/* the client of the scripted device (defined with the other objects below); the scripted RM compares a class with the one the library asks for */
static nvrm_bclient bc;

/* The scripted UVM node. */
static struct {
	int		open_fd[MAX_FD];	/* 1 while open */
	unsigned	opens, closes;
	int	lost_status;
	int		fail_open;		/* errno for the next open */
	int		fail_close_errno;	/* errno of the next close,
						 * which still releases the fd */
	unsigned	fail_ioctl_nth;		/* the nth ioctl fails ... */
	int		fail_ioctl_errno;	/* ... with this errno, or ... */
	uint32_t	fail_status;		/* ... answers this rmStatus */
	int		fail_mmap, fail_munmap;	/* errno */
	/* what the last request looked like */
	unsigned long	last_cmd;
	int		last_fd;
	unsigned	nioctl;
	union {
		nvrm_uvm_init_params init;
		nvrm_uvm_mm_init_params mm;
		nvrm_uvm_register_gpu_params gpu;
		nvrm_uvm_uuid_params uuid;
		nvrm_uvm_register_vaspace_params vas;
		nvrm_uvm_register_channel_params chan;
		nvrm_uvm_unregister_channel_params unchan;
	} last;
	/* the last mapping */
	void		*mmap_addr;
	size_t		mmap_len;
	int		mmap_prot, mmap_flags, mmap_fd;
	off_t		mmap_off;
} S;

static unsigned
open_count(void)
{
	unsigned i, n = 0;

	for (i = 0; i < MAX_FD; i++)
		n += S.open_fd[i];
	return (n);
}

static int
s_open(const char *path, int flags)
{
	unsigned i;

	if (S.fail_open != 0) {
		errno = S.fail_open;
		S.fail_open = 0;
		return (-1);
	}
	CHECK_STR(path, NVRM_UVM_PATH);
	CHECK((flags & O_RDWR) != 0);
	for (i = 0; i < MAX_FD; i++)
		if (!S.open_fd[i]) {
			S.open_fd[i] = 1;
			S.opens++;
			return (FIRST_FD + (int)i);
		}
	errno = EMFILE;
	return (-1);
}

static int
s_close(int fd)
{
	CHECK(fd >= FIRST_FD && fd < FIRST_FD + MAX_FD &&
	    S.open_fd[fd - FIRST_FD]);
	S.open_fd[fd - FIRST_FD] = 0;
	S.closes++;
	if (S.fail_close_errno != 0) {
		errno = S.fail_close_errno;
		S.fail_close_errno = 0;
		return (-1);
	}
	return (0);
}

/* The status field of a request, by the request number. */
static uint32_t *
status_of(uint32_t req, void *p)
{
	switch (req) {
	case NVRM_UVM_REQ_INITIALIZE:
		return (&((nvrm_uvm_init_params *)p)->rmStatus);
	case NVRM_UVM_REQ_MM_INITIALIZE:
		return (&((nvrm_uvm_mm_init_params *)p)->rmStatus);
	case NVRM_UVM_REQ_REGISTER_GPU:
		return (&((nvrm_uvm_register_gpu_params *)p)->rmStatus);
	case NVRM_UVM_REQ_REGISTER_GPU_VASPACE:
		return (&((nvrm_uvm_register_vaspace_params *)p)->rmStatus);
	case NVRM_UVM_REQ_REGISTER_CHANNEL:
		return (&((nvrm_uvm_register_channel_params *)p)->rmStatus);
	case NVRM_UVM_REQ_UNREGISTER_CHANNEL:
		return (&((nvrm_uvm_unregister_channel_params *)p)->rmStatus);
	default:
		return (&((nvrm_uvm_uuid_params *)p)->rmStatus);
	}
}

/* The size of the parameters of a request. */
static size_t
params_size(uint32_t req)
{
	switch (req) {
	case NVRM_UVM_REQ_INITIALIZE:
		return (sizeof(nvrm_uvm_init_params));
	case NVRM_UVM_REQ_MM_INITIALIZE:
		return (sizeof(nvrm_uvm_mm_init_params));
	case NVRM_UVM_REQ_REGISTER_GPU:
		return (sizeof(nvrm_uvm_register_gpu_params));
	case NVRM_UVM_REQ_REGISTER_GPU_VASPACE:
		return (sizeof(nvrm_uvm_register_vaspace_params));
	case NVRM_UVM_REQ_REGISTER_CHANNEL:
		return (sizeof(nvrm_uvm_register_channel_params));
	case NVRM_UVM_REQ_UNREGISTER_CHANNEL:
		return (sizeof(nvrm_uvm_unregister_channel_params));
	default:
		return (sizeof(nvrm_uvm_uuid_params));
	}
}

/* The request number behind a native word, as the module decodes it. */
static uint32_t
decode(unsigned long cmd)
{
	uint32_t c = (uint32_t)cmd;

	if ((c & 0xffff0000u) != 0x20000000u)
		return (0);
	if (((c >> 8) & 0xffu) == NVRM_UVM_NATIVE_GROUP_INIT)
		return (0x30000000u | (c & 0xffu));
	return (c & 0xffffu);
}

static int
s_ioctl(int fd, unsigned long cmd, void *arg)
{
	uint32_t req = decode(cmd);

	CHECK(req != 0);
	CHECK(fd >= FIRST_FD && fd < FIRST_FD + MAX_FD &&
	    S.open_fd[fd - FIRST_FD]);
	S.last_cmd = cmd;
	S.last_fd = fd;
	S.nioctl++;
	if (S.lost_status)
		return (0);
	*status_of(req, arg) = NVRM_UVM_OK;
	memset(&S.last, 0, sizeof(S.last));
	memcpy(&S.last, arg, params_size(req));
	if (S.fail_ioctl_nth != 0 && --S.fail_ioctl_nth == 0) {
		if (S.fail_ioctl_errno != 0) {
			errno = S.fail_ioctl_errno;
			return (-1);
		}
		*status_of(req, arg) = S.fail_status;
	}
	return (0);
}

static void *
s_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	void *p;

	S.mmap_addr = addr;
	S.mmap_len = len;
	S.mmap_prot = prot;
	S.mmap_flags = flags;
	S.mmap_fd = fd;
	S.mmap_off = off;
	if (S.fail_mmap != 0) {
		errno = S.fail_mmap;
		return (MAP_FAILED);
	}
	/* the pages are anonymous: the scripted node has no pager */
	p = mmap(addr, len, prot, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);
	return (p);
}

static int
s_munmap(void *addr, size_t len)
{
	if (S.fail_munmap != 0) {
		errno = S.fail_munmap;
		return (-1);
	}
	return (munmap(addr, len));
}

static const nvrm_uvm_sys script_uvm = {
	.open = s_open, .close = s_close, .ioctl = s_ioctl, .mmap = s_mmap,
	.munmap = s_munmap,
};

/* The scripted RM: allocation of a subdevice, the GID control, the free. */
static struct {
	const char	*gid;		/* the text the GID control answers */
	NvU32		alloc_status, control_status, free_status;
	int		fail_ioctl;	/* the next RM ioctl fails */
	unsigned	allocs, frees, controls;
	NvHandle	freed;
	NvHandle	live;		/* the device's subdevice, 0: none */
	NvHandle	asked;		/* the object of the last control */
} R;

static int
r_ioctl(int fd, unsigned long cmd, void *arg)
{
	if (R.fail_ioctl != 0) {
		R.fail_ioctl = 0;
		errno = EIO;
		return (-1);
	}
	CHECK_EQ(fd, RM_FD);
	if (cmd == IOC_RM_ALLOC) {
		NVOS21_PARAMETERS *p = arg;

		if (p->hClass == nvrm_rm_usermode_class(&bc)) {
			CHECK(R.live != 0);
			CHECK_EQ(p->hObjectParent, R.live);
			p->hObjectNew = H_USERMODE;
			p->status = NV_OK;
			return (0);
		}
		R.allocs++;
		CHECK_EQ(p->hClass, NV20_SUBDEVICE_0);
		CHECK_EQ(p->hObjectParent, H_DEVICE);
		p->status = R.alloc_status;
		/* a device has one subdevice of each instance at a time: the
		 * RM refuses the second (the status is hand-written, not a
		 * recorded answer) */
		if (p->status == NV_OK && R.live != 0)
			p->status = NV_ERR_INSUFFICIENT_RESOURCES;
		if (p->status == NV_OK) {
			p->hObjectNew = H_SUBDEV;
			R.live = H_SUBDEV;
		}
	} else if (cmd == IOC_RM_CONTROL) {
		NVOS54_PARAMETERS *p = arg;
		NV2080_CTRL_GPU_GET_GID_INFO_PARAMS *g =
		    NvP64_VALUE(p->params);

		R.controls++;
		R.asked = p->hObject;
		CHECK(R.live != 0);
		CHECK_EQ(p->hObject, R.live);
		CHECK_EQ(p->cmd, NV2080_CTRL_CMD_GPU_GET_GID_INFO);
		memset(g->data, 0, sizeof(g->data));
		strncpy((char *)g->data, R.gid, sizeof(g->data) - 1);
		p->status = R.control_status;
	} else if (cmd == IOC_RM_FREE) {
		NVOS00_PARAMETERS *p = arg;

		R.frees++;
		R.freed = p->hObjectOld;
		p->status = R.free_status;
		if (p->status == NV_OK && p->hObjectOld == R.live)
			R.live = 0;
	} else
		CHECK(0);
	return (0);
}

static const nvrm_rm_sys script_rm = {
	.ioctl = r_ioctl,
};

static nvrm_backend be = { .fd = RM_FD, .client = H_CLIENT };
/* the classes of the scripted device: the usermode class of a GA10x part, which the library asks for by the device's own list */
static nvrm_bclient bc = { .s = &be, .device = H_DEVICE,
    .vaspace = H_VASPACE, .classes = { AMPERE_USERMODE_A }, .nclasses = 1 };
static nvrm_bchan chn = { .c = &bc, .chan = H_CHANNEL };
static nvrm_uvm_gpu gpu = { .bc = &bc, .uuid = { 1, 2, 3, 4, 5, 6, 7, 8, 9,
    10, 11, 12, 13, 14, 15, 16 } };

static void
script_reset(void)
{
	unsigned i;

	for (i = 0; i < MAX_FD; i++)
		CHECK_EQ(S.open_fd[i], 0);	/* the last test closed all */
	memset(&S, 0, sizeof(S));
	memset(&R, 0, sizeof(R));
	bc.subdevice = 0;
	/* the device is a GA10x part: its row is the one the library resolves
	 * at the first channel client, so the script is not asked for it */
	CHECK(nvrm_chip_find(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GA100,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA102) != NULL);
	bc.row = *nvrm_chip_find(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GA100,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA102);
	bc.have_row = 1;
	R.gid = "GPU-01020304-0506-0708-090a-0b0c0d0e0f10";
	nvrm_uvm_set_sys(&script_uvm);
	nvrm_rm_set_sys(&script_rm);
}

static void
script_done(void)
{
	nvrm_uvm_set_sys(NULL);
	nvrm_rm_set_sys(NULL);
}
