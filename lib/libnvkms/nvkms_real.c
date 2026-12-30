/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_real.c - the real backend: the display device of the driver and the
 *   GPUs it found through libnvrm.
 */

#include <sys/param.h>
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
#include "nvkms_text.h"

static const char modeset_only[] = "path must resolve to the "
    NVKMS_DEVICE_NAME " character device (for example " NVKMS_DEVICE_PATH ")";

static int
real_path_error(const char *path, char *err, size_t errlen, int saved_errno)
{
	const char *message = "cannot open modeset device";

	if (saved_errno == EACCES || saved_errno == EPERM)
		message = "cannot open modeset device (check device permissions)";
	else if (saved_errno == ENOENT && strcmp(path, NVKMS_DEVICE_PATH) == 0)
		message = "missing " NVKMS_DEVICE_PATH " (check the driver, or for tests "
		    "use nvkms_open_opts.backend=fake or nvkms-info --backend fake)";
	else if (saved_errno == ENOENT || saved_errno == ENOTDIR)
		message = "cannot open modeset device (check the requested device path)";
	nvkms_set_err_errno(err, errlen, message, saved_errno);
	return (NVKMS_E_OPEN);
}

static int
real_stat_error(const char *path, char *err, size_t errlen, int saved_errno)
{
	char display_path[PATH_MAX];

	if (saved_errno != EACCES && saved_errno != EPERM)
		return (real_path_error(path, err, errlen, saved_errno));
	nvkms_copy_printable(display_path, sizeof(display_path), path, strlen(path));
	if (err != NULL && errlen > 0)
		(void)snprintf(err, errlen,
		    "check parent directory search permissions for %s: %s",
		    display_path, strerror(saved_errno));
	return (NVKMS_E_OPEN);
}

static int
real_check_path(const char *path, char *err, size_t errlen)
{
	char name[SPECNAMELEN + 1];
	struct stat st;

	if (stat(path, &st) != 0)
		return (real_stat_error(path, err, errlen, errno));
	if (!S_ISCHR(st.st_mode) ||
	    devname_r(st.st_rdev, S_IFCHR, name, sizeof(name)) == NULL ||
	    strcmp(name, NVKMS_DEVICE_NAME) != 0) {
		nvkms_set_err(err, errlen, modeset_only);
		return (NVKMS_E_OPEN);
	}
	return (NVKMS_OK);
}

static int
real_open(nvkms_backend **bep, const nvkms_open_opts *opts, char *err,
    size_t errlen)
{
	const nvrm_enum_opts rmopts = { .backend = "rm" };
	char device_name[SPECNAMELEN + 1];
	struct nvkms_real *r;
	const char *path;
	char rmerr[128];
	int flags, rc;

	*bep = NULL;
	path = opts != NULL && opts->device_path != NULL ?
	    opts->device_path : NVKMS_DEVICE_PATH;
	if (strnlen(path, PATH_MAX) == PATH_MAX) {
		nvkms_set_err_errno(err, errlen, "modeset device path", ENAMETOOLONG);
		return (NVKMS_E_OPEN);
	}
	rc = real_check_path(path, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	r = calloc(1, sizeof(*r));
	if (r == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	flags = (opts != NULL && (opts->flags & NVKMS_OPEN_READONLY) != 0) ?
	    O_RDONLY : O_RDWR;
	/* The path may change after stat. Avoid a blocking open and check the
	 * identity of the descriptor itself before sending any requests. */
	r->fd = open(path, flags | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
	if (r->fd < 0) {
		rc = real_path_error(path, err, errlen, errno);
		free(r);
		return (rc);
	}
	if (fdevname_r(r->fd, device_name, sizeof(device_name)) == NULL ||
	    strcmp(device_name, NVKMS_DEVICE_NAME) != 0) {
		nvkms_set_err(err, errlen, modeset_only);
		rc = NVKMS_E_OPEN;
		goto fail;
	}
	/* Only RM's real provider can supply IDs for the modeset device. */
	rc = nvrm_enumerate(&r->rm, &rmopts, rmerr, sizeof(rmerr));
	if (rc != NVRM_OK) {
		nvkms_set_err(err, errlen, rmerr);
		rc = rc == NVRM_E_VERSION ? NVKMS_E_VERSION : NVKMS_E_NOBACKEND;
		goto fail;
	}
	*bep = (nvkms_backend *)r;
	return (NVKMS_OK);

fail:
	(void)close(r->fd);
	free(r);
	return (rc);
}

static void
real_close(nvkms_backend *be)
{
	struct nvkms_real *r = (struct nvkms_real *)be;

	if (r == NULL)
		return;
	nvrm_close(r->rm);
	(void)close(r->fd);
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
real_list_gpus(nvkms_backend *be, nvkms_gpu_entry *list, unsigned max,
    unsigned *n, char *err, size_t errlen)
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
		nvkms_gpu_entry *entry = &list[count];
		nvkms_gpu *gpu = &entry->identity;

		if (dev == NULL)
			continue;
		info = nvrm_device_info_get(dev);
		/* The public identity of a GPU is its RM GPU ID, a plain
		 * integer in the listing: a GPU RM does not identify has no
		 * identity to list, and the instance does not replace it. */
		if (!NVRM_HAVE(info->rm_gpu_id))
			continue;
		*entry = (nvkms_gpu_entry){0};
		entry->have_rm_device_instance =
		    nvrm_device_rm_instance(dev, &entry->rm_device_instance);
		gpu->rm_gpu_id = (uint32_t)info->rm_gpu_id.value;
		name = &info->device_name;
		if (NVRM_HAVE(*name))
			nvkms_copy_printable(gpu->name,
			    sizeof(gpu->name), name->value, sizeof(name->value));
		if (NVRM_HAVE(info->uuid))
			nvkms_copy_printable(gpu->uuid,
			    sizeof(gpu->uuid), info->uuid.value,
			    sizeof(info->uuid.value));
		count++;
	}
	*n = count;
	return (NVKMS_OK);
}

static int
real_alloc_device(nvkms_backend *be, const nvkms_gpu_entry *gpu,
    nvkms_device **devp, char *err, size_t errlen)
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
	rc = nvkms_query_device(r, gpu->rm_device_instance, dev, err, errlen);
	if (rc != NVKMS_OK) {
		(void)nvkms_query_free(r, dev);
		free(dev);
		return (rc);
	}
	*devp = dev;
	return (NVKMS_OK);
}

static int
real_free_device(nvkms_backend *be, nvkms_device *dev)
{
	struct nvkms_real *r = (struct nvkms_real *)be;
	int rc;

	rc = nvkms_query_free(r, dev);
	free(dev);
	return (rc);
}

const nvkms_backend_ops nvkms_real_ops = {
	.name = "nvkms",
	.open = real_open,
	.close = real_close,
	.driver_version = real_driver_version,
	.list_gpus = real_list_gpus,
	.alloc_device = real_alloc_device,
	.free_device = real_free_device,
};
