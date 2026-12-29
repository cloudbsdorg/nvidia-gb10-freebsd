/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_uvm.c - the native UVM transport: /dev/nvidia-uvm through the
 *   module's native request words (nvrm_uvm_abi.h), never another
 *   encoding.  The system calls and the module's answers are told apart: a
 *   failed ioctl(2) is NVRM_E_IO with the errno, a request the module refused
 *   is NVRM_E_RM with the rmStatus.
 *
 *   node_open      open the node (the primary descriptor)
 *   initialize     UVM_INITIALIZE on it
 *   mm_bind        open a second descriptor, UVM_MM_INITIALIZE(primary) on it
 *   gpu_register   UVM_REGISTER_GPU(uuid, RM control fd, RM client)
 *   ...            the VA space, the channels, in the same way
 *   range_map      mmap of the primary descriptor, offset = address
 *   mm_unbind, node_close   close the descriptors (a failed close(2) is
 *                  NVRM_E_IO, and the descriptor is gone all the same)
 */
#include <sys/mman.h>
#include <sys/ioctl.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <class/cl2080.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <nvmisc.h>

#include "nvrm_rm_priv.h"
#include "nvrm_rm_chan_priv.h"
#include "nvrm_rm_mem_priv.h"
#include "nvrm_rm_uvm.h"
#include "nvrm_uvm_abi.h"

#define UUID_PREFIX		"GPU-"
#define UUID_TEXT_BYTES		36
#define UUID_DASH_AT_1		8
#define UUID_DASH_AT_2		13
#define UUID_DASH_AT_3		18
#define UUID_DASH_AT_4		23
#define HEX_NIBBLE_BITS		4
#define HEX_BYTE_DIGITS		2	/* the digits of one byte */
#define HEX_DIGIT_A		10	/* the value of the digit 'a' */

struct nvrm_buvm {
	int	fd;		/* the primary descriptor: the VA space */
	int	mm_fd;		/* the secondary descriptor, or -1 */
};

static int real_open(const char *p, int f) { return (open(p, f)); }
static int real_close(int fd) { return (close(fd)); }
static int real_ioctl(int fd, unsigned long c, void *a)
{
	return (ioctl(fd, c, a));
}

const nvrm_uvm_sys nvrm_uvm_real_sys = {
	.open = real_open, .close = real_close, .ioctl = real_ioctl,
	.mmap = mmap, .munmap = munmap,
};

static const nvrm_uvm_sys *sys = &nvrm_uvm_real_sys;

void
nvrm_uvm_set_sys(const nvrm_uvm_sys *s)
{
	sys = s != NULL ? s : &nvrm_uvm_real_sys;
}

/* The name of a request, for the message that tells it failed. */
static const char *
req_name(unsigned req)
{
	switch (req) {
	case NVRM_UVM_REQ_INITIALIZE:
		return ("UVM_INITIALIZE");
	case NVRM_UVM_REQ_MM_INITIALIZE:
		return ("UVM_MM_INITIALIZE");
	case NVRM_UVM_REQ_REGISTER_GPU:
		return ("UVM_REGISTER_GPU");
	case NVRM_UVM_REQ_UNREGISTER_GPU:
		return ("UVM_UNREGISTER_GPU");
	case NVRM_UVM_REQ_REGISTER_GPU_VASPACE:
		return ("UVM_REGISTER_GPU_VASPACE");
	case NVRM_UVM_REQ_UNREGISTER_GPU_VASPACE:
		return ("UVM_UNREGISTER_GPU_VASPACE");
	case NVRM_UVM_REQ_REGISTER_CHANNEL:
		return ("UVM_REGISTER_CHANNEL");
	default:
		return ("UVM_UNREGISTER_CHANNEL");
	}
}

/* One request: the system call, then the module's status. */
static int
call(int fd, unsigned req, void *params, uint32_t *status, char *err,
    size_t errlen)
{
	int e;

	const uint32_t pending = UINT32_MAX;

	*status = pending;
	if (sys->ioctl(fd, NVRM_UVM_NATIVE(req), params) != 0) {
		e = errno;	/* before anything else can change it */
		if (e == EAGAIN) {
			/* the module's lock was busy: it did nothing */
			snprintf(err, errlen, "%s: the module was busy (the "
			    "system call failed: %s): repeat the call",
			    req_name(req), strerror(e));
			return (NVRM_E_AGAIN);
		}
		snprintf(err, errlen, "%s: the system call failed: %s",
		    req_name(req), strerror(e));
		return (NVRM_E_IO);
	}
	if (*status == pending) {
		snprintf(err, errlen, "%s returned no rmStatus", req_name(req));
		return (NVRM_E_IO);
	}
	if (*status != NVRM_UVM_OK) {
		snprintf(err, errlen, "%s refused (rmStatus %#x)",
		    req_name(req), (unsigned)*status);
		return (NVRM_E_RM);
	}
	return (NVRM_OK);
}

static int
open_node(int *fd, char *err, size_t errlen)
{
	int e;

	*fd = sys->open(NVRM_UVM_PATH, O_RDWR | O_CLOEXEC);
	if (*fd < 0) {
		e = errno;	/* before anything else can change it */
		snprintf(err, errlen, "%s: %s%s", NVRM_UVM_PATH,
		    strerror(e), e == ENOENT ? " (load the nvidia-uvm "
		    "kernel module)" : e == EACCES ? " (check the "
		    "permissions of the node)" : "");
		/* only an absent node is NVRM_E_OPEN: a refusal of the
		 * system call (permission, descriptors) is NVRM_E_IO */
		return (e == ENOENT ? NVRM_E_OPEN : NVRM_E_IO);
	}
	return (NVRM_OK);
}

static int
rm_node_open(nvrm_buvm **sp, char *err, size_t errlen)
{
	nvrm_buvm *s = NVRM_CALLOC(1, sizeof(*s));
	int rc;

	if (s == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	s->mm_fd = -1;
	rc = open_node(&s->fd, err, errlen);
	if (rc != NVRM_OK) {
		free(s);
		return (rc);
	}
	*sp = s;
	return (NVRM_OK);
}

static int
rm_initialize(nvrm_buvm *s, uint64_t flags, char *err, size_t errlen)
{
	nvrm_uvm_init_params p;

	memset(&p, 0, sizeof(p));
	p.flags = flags;
	return (call(s->fd, NVRM_UVM_REQ_INITIALIZE, &p, &p.rmStatus, err,
	    errlen));
}

static int
rm_mm_bind(nvrm_buvm *s, char *err, size_t errlen)
{
	nvrm_uvm_mm_init_params p;
	int fd, rc;

	rc = open_node(&fd, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	memset(&p, 0, sizeof(p));
	p.uvmFd = s->fd;
	rc = call(fd, NVRM_UVM_REQ_MM_INITIALIZE, &p, &p.rmStatus, err,
	    errlen);
	if (rc != NVRM_OK) {
		(void)sys->close(fd);
		return (rc);
	}
	s->mm_fd = fd;
	return (NVRM_OK);
}

/* What the module reads of every registration: the GPU's UUID, the RM
 * control descriptor and the RM client. */
struct ids {
	uint8_t		*uuid;
	int32_t		*rm_fd;
	uint32_t	*client;
};

static void
fill_ids(const struct ids *to, const nvrm_uvm_gpu *g)
{
	memcpy(to->uuid, g->uuid, NVRM_UVM_UUID_BYTES);
	*to->rm_fd = g->bc->s->fd;
	*to->client = g->bc->s->client;
}

static int
rm_gpu_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	nvrm_uvm_register_gpu_params p;
	struct ids ids = { p.gpu_uuid, &p.rmCtrlFd, &p.hClient };

	memset(&p, 0, sizeof(p));
	fill_ids(&ids, g);
	return (call(s->fd, NVRM_UVM_REQ_REGISTER_GPU, &p, &p.rmStatus, err,
	    errlen));
}

static int
rm_vaspace_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	nvrm_uvm_register_vaspace_params p;
	struct ids ids = { p.gpuUuid, &p.rmCtrlFd, &p.hClient };

	memset(&p, 0, sizeof(p));
	fill_ids(&ids, g);
	p.hVaSpace = g->bc->vaspace;
	return (call(s->fd, NVRM_UVM_REQ_REGISTER_GPU_VASPACE, &p,
	    &p.rmStatus, err, errlen));
}

static int
rm_chan_register(nvrm_buvm *s, const nvrm_uvm_gpu *g, const nvrm_uvm_chan *c,
    char *err, size_t errlen)
{
	nvrm_uvm_register_channel_params p;
	struct ids ids = { p.gpuUuid, &p.rmCtrlFd, &p.hClient };

	memset(&p, 0, sizeof(p));
	fill_ids(&ids, g);
	p.hChannel = c->b->chan;
	p.base = c->base;
	p.length = c->length;
	return (call(s->fd, NVRM_UVM_REQ_REGISTER_CHANNEL, &p, &p.rmStatus,
	    err, errlen));
}

static int
rm_chan_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g,
    const nvrm_uvm_chan *c, char *err, size_t errlen)
{
	nvrm_uvm_unregister_channel_params p;

	memset(&p, 0, sizeof(p));
	memcpy(p.gpuUuid, g->uuid, sizeof(p.gpuUuid));
	p.hClient = g->bc->s->client;
	p.hChannel = c->b->chan;
	return (call(s->fd, NVRM_UVM_REQ_UNREGISTER_CHANNEL, &p, &p.rmStatus,
	    err, errlen));
}

static int
uuid_call(nvrm_buvm *s, unsigned req, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	nvrm_uvm_uuid_params p;

	memset(&p, 0, sizeof(p));
	memcpy(p.gpu_uuid, g->uuid, sizeof(p.gpu_uuid));
	return (call(s->fd, req, &p, &p.rmStatus, err, errlen));
}

static int
rm_vaspace_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	return (uuid_call(s, NVRM_UVM_REQ_UNREGISTER_GPU_VASPACE, g, err,
	    errlen));
}

static int
rm_gpu_unregister(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
    size_t errlen)
{
	return (uuid_call(s, NVRM_UVM_REQ_UNREGISTER_GPU, g, err, errlen));
}

static int
rm_range_map(nvrm_buvm *s, uint64_t addr, uint64_t bytes, uint64_t *got,
    char *err, size_t errlen)
{
	void *p;
	int e;

	if (addr > (uint64_t)INT64_MAX) {
		snprintf(err, errlen, "%#jx is not a file offset",
		    (uintmax_t)addr);
		return (NVRM_E_RANGE);
	}
	p = sys->mmap((void *)(uintptr_t)addr, bytes, PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_FIXED | MAP_EXCL, s->fd, (off_t)addr);
	if (p == MAP_FAILED) {
		e = errno;	/* before anything else can change it */
		/* the module's lock was busy: another address would not
		 * help, the same call may be repeated */
		if (e == EAGAIN) {
			snprintf(err, errlen, "mmap at %#jx: the module was "
			    "busy (%s): repeat the call", (uintmax_t)addr,
			    strerror(e));
			return (NVRM_E_AGAIN);
		}
		snprintf(err, errlen, "mmap at %#jx: %s", (uintmax_t)addr,
		    strerror(e));
		return (nvrm_mmap_range_taken(addr, e) ||
		    e == EADDRINUSE ? NVRM_E_BUSY : NVRM_E_IO);
	}
	*got = (uint64_t)(uintptr_t)p;
	return (NVRM_OK);
}

static int
rm_range_unmap(nvrm_buvm *s, uint64_t addr, uint64_t bytes, char *err,
    size_t errlen)
{
	(void)s;
	if (sys->munmap((void *)(uintptr_t)addr, bytes) != 0) {
		snprintf(err, errlen, "munmap at %#jx: %s", (uintmax_t)addr,
		    strerror(errno));
		return (NVRM_E_IO);
	}
	return (NVRM_OK);
}

/* close(2) of a descriptor: NVRM_E_IO with the errno when it failed.  The
 * descriptor is released either way. */
static int
close_fd(int fd, char *err, size_t errlen)
{
	if (sys->close(fd) != 0) {
		snprintf(err, errlen, "close(2) of descriptor %d: %s", fd,
		    strerror(errno));
		return (NVRM_E_IO);
	}
	return (NVRM_OK);
}

static int
rm_mm_unbind(nvrm_buvm *s, int owner, char *err, size_t errlen)
{
	int rc = NVRM_OK;

	(void)owner;
	if (s->mm_fd >= 0)
		rc = close_fd(s->mm_fd, err, errlen);
	s->mm_fd = -1;
	return (rc);
}

static int
rm_node_close(nvrm_buvm *s, int owner, char *err, size_t errlen)
{
	int rc;

	(void)owner;
	rc = close_fd(s->fd, err, errlen);
	free(s);
	return (rc);
}

/* The value of the two hex digits at p, or -1. */
static int
hex_byte(const char *p)
{
	int v = 0, i;

	for (i = 0; i < HEX_BYTE_DIGITS; i++) {
		if (!isxdigit((unsigned char)p[i]))
			return (-1);
		v = (v << HEX_NIBBLE_BITS) | (isdigit((unsigned char)p[i]) ?
		    p[i] - '0' :
		    tolower((unsigned char)p[i]) - 'a' + HEX_DIGIT_A);
	}
	return (v);
}

/* "GPU-xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" into its 16 bytes.  The text
 * is 36 characters with a dash at four fixed places: the 32 others are
 * hexadecimal pairs, and the pairs never run over a dash, so exactly 16 bytes
 * are written. */
static int
parse_uuid(const char *t, uint8_t uuid[16])
{
	const char *p;
	unsigned n = 0, at;
	int v;

	if (strncmp(t, UUID_PREFIX, strlen(UUID_PREFIX)) != 0 ||
	    strlen(t + strlen(UUID_PREFIX)) != UUID_TEXT_BYTES)
		return (-1);
	t += strlen(UUID_PREFIX);
	for (p = t; *p != '\0'; ) {
		at = (unsigned)(p - t);
		if (at == UUID_DASH_AT_1 || at == UUID_DASH_AT_2 ||
		    at == UUID_DASH_AT_3 || at == UUID_DASH_AT_4) {
			if (*p != '-')
				return (-1);
			p++;
			continue;
		}
		v = hex_byte(p);
		if (v < 0)
			return (-1);
		uuid[n++] = (uint8_t)v;
		p += HEX_BYTE_DIGITS;
	}
	return (0);
}

/* The GPU's UUID, as the RM names it.  A device has one subdevice of an
 * instance at a time, and a client with a channel holds it
 * (nvrm_rm_usermode_alloc()): that one is asked.  Without it one is made for
 * the asking and freed again; when the RM refuses that free, the client keeps
 * it, for the device still has it.  The caller holds the client's lock, so no
 * channel is created meanwhile. */
static int
rm_gpu_uuid(nvrm_bclient *c, uint8_t uuid[16], char *err, size_t errlen)
{
	NV2080_ALLOC_PARAMETERS sp;
	NV2080_CTRL_GPU_GET_GID_INFO_PARAMS gid;
	NvHandle h = c->subdevice;
	NvU32 st;
	int rc = NVRM_OK;

	if (h == 0) {
		memset(&sp, 0, sizeof(sp));
		h = nvrm_rm_new_handle(c->s);
		st = nvrm_rm_alloc(c->s, c->device, &h, NV20_SUBDEVICE_0, &sp,
		    sizeof(sp));
		if (st != NV_OK)
			return (nvrm_rmm_status_fail(err, errlen,
			    "the subdevice allocation", st));
	}
	memset(&gid, 0, sizeof(gid));
	gid.flags = DRF_DEF(2080_GPU_CMD, _GPU_GET_GID_FLAGS, _FORMAT, _ASCII) |
	    DRF_DEF(2080_GPU_CMD, _GPU_GET_GID_FLAGS, _TYPE, _SHA1);
	st = nvrm_rm_control(c->s, h, NV2080_CTRL_CMD_GPU_GET_GID_INFO, &gid,
	    sizeof(gid));
	if (st != NV_OK)
		rc = nvrm_rmm_status_fail(err, errlen, "the GPU's GID", st);
	else {
		gid.data[sizeof(gid.data) - 1] = 0;
		if (parse_uuid((const char *)gid.data, uuid) != 0) {
			snprintf(err, errlen, "the GPU's GID is not a UUID");
			rc = NVRM_E_RM;
		}
	}
	if (h == c->subdevice)
		return (rc);		/* the client's own stays */
	st = nvrm_rm_free(c->s, c->device, h);
	if (st == NV_OK)
		return (rc);
	c->subdevice = h;
	return (rc != NVRM_OK ? rc : nvrm_rmm_status_fail(err, errlen,
	    "the free of the subdevice", st));
}

const nvrm_uvm_ops nvrm_rm_uvm_ops = {
	.gpu_uuid = rm_gpu_uuid,
	.node_open = rm_node_open,
	.initialize = rm_initialize,
	.mm_bind = rm_mm_bind,
	.gpu_register = rm_gpu_register,
	.vaspace_register = rm_vaspace_register,
	.chan_register = rm_chan_register,
	.chan_unregister = rm_chan_unregister,
	.vaspace_unregister = rm_vaspace_unregister,
	.gpu_unregister = rm_gpu_unregister,
	.range_map = rm_range_map,
	.range_unmap = rm_range_unmap,
	.mm_unbind = rm_mm_unbind,
	.node_close = rm_node_close,
};
