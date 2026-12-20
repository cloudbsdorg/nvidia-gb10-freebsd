/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_real_priv.h - the real backend: the display device and the GPUs it
 *   found through libnvrm.  Included only by the files of the backend.
 */
#ifndef _NVKMS_REAL_PRIV_H_
#define _NVKMS_REAL_PRIV_H_

#include <limits.h>
#include <stdint.h>

#include <nvrm/nvrm.h>

#include "nvkms_backend.h"

#ifndef NVKMS_PATH_MAX
#define NVKMS_PATH_MAX		PATH_MAX
#endif

/* The node the driver serves the NVKMS interface on. */
#define NVKMS_DEVICE_PATH	"/dev/nvidia-modeset"

struct nvkms_real {
	int	fd;
	char	path[NVKMS_PATH_MAX];
	/* The GPUs, found through libnvrm: the RM device id of a GPU is
	 * what the NVKMS device allocation names. */
	nvrm_ctx	*rm;
};

/* The NVKMS requests (nvkms_query.c): read the display of a GPU. */
int	nvkms_query_device(struct nvkms_real *r, uint32_t rm_gpu_id,
	    nvkms_device *dev, char *err, size_t errlen);
void	nvkms_query_free(struct nvkms_real *r, nvkms_device *dev);

#endif /* _NVKMS_REAL_PRIV_H_ */
