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
	uint32_t	dpy_id;		/* the display the connector drives */
	unsigned	nmode;
	nvkms_mode	*mode;
	nvkms_edid	edid;
};

struct nvkms_head {
	nvkms_disp	*disp;
	unsigned	index;		/* the head in the disp */
	uint32_t	dpy_id;		/* the display the head drives */
	unsigned	connector;	/* the connector in the disp */
};

struct nvkms_ctx {
	const struct nvkms_backend_ops *ops;
	nvkms_backend	*be;
	unsigned	ngpu;
	nvkms_gpu	gpu[NVKMS_MAX_GPUS];
	nvrm_version	driver;		/* the version the driver speaks */
};

/*
 * The provider table.  A provider opens the display device, reports the
 * version it speaks, lists the GPUs and allocates the display device of a
 * GPU.  The framework holds no name of a chip, a board or a machine.
 */
/* The score of a provider: the higher one wins among the usable ones.  The
 * driver beats the fixtures, so a machine with a driver reads the driver. */
#define NVKMS_BACKEND_SCORE_REAL	10
#define NVKMS_BACKEND_SCORE_FAKE	1

typedef struct nvkms_backend_ops {
	const char	*name;
	int		score;		/* higher wins among usable backends */
	/* 1 when this backend can run on this host. */
	int		(*probe)(void);
	/* Open the display device.  Returns enum nvkms_error. */
	int		(*open)(nvkms_backend **be, const nvkms_open_opts *opts,
		    char *err, size_t errlen);
	void		(*close)(nvkms_backend *be);
	/* The version the driver speaks: a string and its integer parts. */
	void		(*driver_version)(nvkms_backend *be, nvrm_version *out);
	/* The GPUs: the RM device id and the identity of each. */
	int		(*list_gpus)(nvkms_backend *be, nvkms_gpu *list,
		    unsigned max, unsigned *n, char *err, size_t errlen);
	/* The display device of a GPU, with everything read from it. */
	int		(*alloc_device)(nvkms_backend *be, const nvkms_gpu *gpu,
		    nvkms_device **devp, char *err, size_t errlen);
	void		(*free_device)(nvkms_backend *be, nvkms_device *dev);
} nvkms_backend_ops;

/* Registry: the providers, and the one that is selected. */
int	nvkms_backend_register(const nvkms_backend_ops *ops);
const nvkms_backend_ops *nvkms_backend_select(const char *name);
void	nvkms_registry_builtin(void);
extern const nvkms_backend_ops nvkms_backend_real_ops;
extern const nvkms_backend_ops nvkms_backend_fake_ops;

/* The message of a failure, in the caller's buffer. */
void	nvkms_set_err(char *buf, size_t len, const char *msg);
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

void	nvkms_add_heads(nvkms_disp *disp, uint32_t dpy_id, uint32_t head_mask,
	    unsigned connector_index);

#endif /* _NVKMS_BACKEND_H_ */
