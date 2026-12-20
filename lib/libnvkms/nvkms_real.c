/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_real.c - the real backend: the display device of the driver and the
 *   GPUs it found through libnvrm.
 */

#include <sys/types.h>
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>

#include "nvkms_real_priv.h"

static int
real_probe(void)
{
	struct stat st;

	if (stat(NVKMS_DEVICE_PATH, &st) != 0)
		return (0);
	return (S_ISCHR(st.st_mode));
}

static int
real_open(nvkms_backend **bep, const nvkms_open_opts *opts, char *err,
    size_t errlen)
{
	struct nvkms_real *r;
	const char *path;
	char rmerr[128];
	int flags;
	int rc;

	*bep = NULL;
	r = calloc(1, sizeof(*r));
	if (r == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	r->fd = -1;
	path = opts != NULL && opts->device_path != NULL ?
	    opts->device_path : NVKMS_DEVICE_PATH;
	(void)snprintf(r->path, sizeof(r->path), "%s", path);
	/* The GPUs come from libnvrm: the RM device id of a GPU is what
	 * the NVKMS device allocation names. */
	rc = nvrm_enumerate(&r->rm, NULL, rmerr, sizeof(rmerr));
	if (rc != NVRM_OK) {
		nvkms_set_err(err, errlen, rmerr);
		free(r);
		return (rc == NVRM_E_VERSION ? NVKMS_E_VERSION :
		    NVKMS_E_NOBACKEND);
	}
	flags = (opts != NULL && (opts->flags & NVKMS_OPEN_READONLY) != 0) ?
	    O_RDONLY : O_RDWR;
	r->fd = open(r->path, flags);
	if (r->fd < 0) {
		nvkms_set_err_errno(err, errlen, "cannot open the display device",
		    errno);
		nvrm_close(r->rm);
		free(r);
		return (NVKMS_E_OPEN);
	}
	*bep = (nvkms_backend *)r;
	return (NVKMS_OK);
}

static void
real_close(nvkms_backend *be)
{
	struct nvkms_real *r = (struct nvkms_real *)be;

	if (r == NULL)
		return;
	if (r->fd >= 0)
		(void)close(r->fd);
	nvrm_close(r->rm);
	free(r);
}

static void
real_driver_version(nvkms_backend *be, nvrm_version *out)
{
	struct nvkms_real *r = (struct nvkms_real *)be;
	const nvrm_version *v;

	memset(out, 0, sizeof(*out));
	if (r->rm == NULL)
		return;
	v = nvrm_driver_version(r->rm);
	if (v != NULL)
		*out = *v;
}

static int
real_list_gpus(nvkms_backend *be, nvkms_gpu *list, unsigned max, unsigned *n,
    char *err, size_t errlen)
{
	struct nvkms_real *r = (struct nvkms_real *)be;
	unsigned i, count = 0;

	*n = 0;
	if (r->rm == NULL)
		return (NVKMS_OK);
	for (i = 0; i < nvrm_device_count(r->rm) && count < max; i++) {
		nvrm_device *dev = nvrm_device_get(r->rm, i);
		const nvrm_device_info *info;
		const nvrm_str *name;

		if (dev == NULL)
			continue;
		info = nvrm_device_info_get(dev);
		/* A GPU without an RM device id cannot be given a display
		 * device: the allocation names the GPU by that id. */
		if (!NVRM_HAVE(info->rm_gpu_id))
			continue;
		list[count].rm_gpu_id = (uint32_t)info->rm_gpu_id.value;
		list[count].name[0] = '\0';
		list[count].uuid[0] = '\0';
		name = &info->device_name;
		if (NVRM_HAVE(*name))
			(void)snprintf(list[count].name,
			    sizeof(list[count].name), "%s", name->value);
		if (NVRM_HAVE(info->uuid))
			(void)snprintf(list[count].uuid,
			    sizeof(list[count].uuid), "%s", info->uuid.value);
		count++;
	}
	*n = count;
	return (NVKMS_OK);
}

static int
real_alloc_device(nvkms_backend *be, const nvkms_gpu *gpu, nvkms_device **devp,
    char *err, size_t errlen)
{
	struct nvkms_real *r = (struct nvkms_real *)be;
	nvkms_device *dev;
	int rc;

	*devp = NULL;
	dev = calloc(1, sizeof(*dev));
	if (dev == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	rc = nvkms_query_device(r, gpu->rm_gpu_id, dev, err, errlen);
	if (rc != NVKMS_OK) {
		nvkms_query_free(r, dev);
		free(dev);
		return (rc);
	}
	*devp = dev;
	return (NVKMS_OK);
}

static void
real_free_device(nvkms_backend *be, nvkms_device *dev)
{
	struct nvkms_real *r = (struct nvkms_real *)be;

	nvkms_query_free(r, dev);
	free(dev);
}

const nvkms_backend_ops nvkms_backend_real_ops = {
	.name = "nvkms",
	.score = NVKMS_BACKEND_SCORE_REAL,
	.probe = real_probe,
	.open = real_open,
	.close = real_close,
	.driver_version = real_driver_version,
	.list_gpus = real_list_gpus,
	.alloc_device = real_alloc_device,
	.free_device = real_free_device,
};
