/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_backend.h - the backend provider table and the display model: the
 * context, the device, the disp, the connector and the head records.  The
 * public header declares the types opaque; this header holds them.
 */
#ifndef _NVKMS_BACKEND_H_
#define _NVKMS_BACKEND_H_

#include <sys/cdefs.h>

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <nvkms/nvkms.h>

typedef struct nvkms_backend nvkms_backend;	/* backend private */

struct nvkms_device {
	nvkms_ctx	*ctx;
	uint32_t	rm_gpu_id;
	uint32_t	handle;		/* the handle the driver gave */
	unsigned	ndisp;
	nvkms_disp	*disp;
};

struct nvkms_disp {
	nvkms_device	*dev;
	uint32_t	handle;
	unsigned	nconn;
	nvkms_connector *conn;
	unsigned	nhead;
	nvkms_head	*head;
	char		gpu_string[NVKMS_GPU_STRING_MAX];
};

struct nvkms_connector {
	nvkms_disp	*disp;
	uint32_t	handle;
	int		type;		/* enum nvkms_connector_type */
	int		signal_format;	/* enum nvkms_signal_format */
	int		connected;
	uint32_t	dpy_id;		/* the static display of the connector */
	uint32_t	possible_heads;	/* hardware routing capability */
	unsigned	nmode;
	nvkms_mode	*mode;
	nvkms_edid	edid;
};

struct nvkms_head {
	unsigned	index;		/* the head in the disp */
	uint32_t	dpy_id;		/* NVKMS_DPY_UNKNOWN in this slice */
	unsigned	connector;	/* NVKMS_CONNECTOR_UNKNOWN in this slice */
};

/* Private GPU record. Public identity keeps the GPU ID from RM. */
typedef struct nvkms_gpu_entry {
	nvkms_gpu	identity;
	uint32_t	rm_device_instance;
	bool		have_rm_device_instance;
} nvkms_gpu_entry;

struct nvkms_ctx {
	const struct nvkms_backend_ops *ops;
	nvkms_backend	*be;
	unsigned	ngpu;
	nvkms_gpu_entry gpu[NVKMS_MAX_GPUS];
	nvrm_version	driver;		/* the version the driver speaks */
};

/*
 * The provider table.  A provider opens the display device, reports the
 * version it speaks, lists the GPUs and allocates the display device of a
 * GPU.  The framework holds no name of a chip, a board or a machine.
 */
typedef struct nvkms_backend_ops {
	const char	*name;
	/* Open the display device.  Returns enum nvkms_error. */
	int		(*open)(nvkms_backend **be, const nvkms_open_opts *opts,
		    char *err, size_t errlen);
	void		(*close)(nvkms_backend *be);
	/* The version the driver speaks: a string and its integer parts. */
	void		(*driver_version)(nvkms_backend *be, nvrm_version *out);
	/* The GPUs, their public identities and any RM device instances. */
	int		(*list_gpus)(nvkms_backend *be, nvkms_gpu_entry *list,
		    unsigned max, unsigned *n, char *err, size_t errlen);
	/* The display device of a GPU, with everything read from it. */
	int		(*alloc_device)(nvkms_backend *be, const nvkms_gpu_entry *gpu,
		    nvkms_device **devp, char *err, size_t errlen);
	/* NVKMS_OK, or NVKMS_E_IO when the driver refused to release the device: the object
	 * of the caller is gone either way. */
	int		(*free_device)(nvkms_backend *be, nvkms_device *dev);
} nvkms_backend_ops;

const nvkms_backend_ops *nvkms_backend_select(const char *name);
void	nvkms_backend_name_error(const char *name, bool from_env, char *err,
	    size_t errlen);

/* The message of a failure, in the caller's buffer. */
void	nvkms_set_err(char *buf, size_t len, const char *msg);
/* The same, from a printf format. */
void	nvkms_set_errf(char *buf, size_t len, const char *fmt, ...)
	    __printflike(3, 4);
/* The message of an NVKMS request that failed, with the errno it failed
 * with. */
void	nvkms_set_err_errno(char *buf, size_t len, const char *what,
	    int err);

/* The EDID of a connector: the bytes and what was read out of them. */
void	nvkms_edid_parse(nvkms_edid *edid);

/* The JSON writers of the parts of the document the tool does not write
 * itself (the public header declares the others). */
void	nvkms_json_edid(FILE *fp, const nvkms_edid *edid);
void	nvkms_json_preferred_mode(FILE *fp, const nvkms_connector *conn);

/* Inventory scope: only static displays, including their connection state. */
#define NVKMS_DISPLAY_SCOPE_STATIC	"static"

void	nvkms_init_heads(nvkms_disp *disp, unsigned count);

/* Every set bit must name a head on the same disp. */
static inline bool
nvkms_possible_heads_valid(const nvkms_disp *disp, uint32_t mask)
{
	return (disp->nhead >= sizeof(mask) * CHAR_BIT ||
	    (mask >> disp->nhead) == 0);
}

#endif /* _NVKMS_BACKEND_H_ */
