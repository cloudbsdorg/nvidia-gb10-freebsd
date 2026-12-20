/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvkms/nvkms.h>

#define SECOND_DISP_LOOKUP 2

const nvkms_edid *__real_nvkms_connector_edid(const nvkms_connector *);
int __real_nvkms_gpu_get(const nvkms_ctx *, unsigned, nvkms_gpu *);
int __real_nvkms_device_disp_get(const nvkms_device *, unsigned, nvkms_disp **);
int __real_nvkms_device_alloc(nvkms_ctx *, unsigned, nvkms_device **, char *, size_t);

int
__wrap_nvkms_gpu_get(const nvkms_ctx *ctx, unsigned index, nvkms_gpu *gpu)
{
	if (index == 1 && getenv("NVKMS_TEST_GPU_LOOKUP") != NULL)
		return (NVKMS_E_NODEV);
	return (__real_nvkms_gpu_get(ctx, index, gpu));
}

int
__wrap_nvkms_device_disp_get(const nvkms_device *dev, unsigned index,
    nvkms_disp **disp)
{
	static unsigned queries;

	if (++queries == SECOND_DISP_LOOKUP && getenv("NVKMS_TEST_DISP_LOOKUP") != NULL)
		return (NVKMS_E_NODEV);
	return (__real_nvkms_device_disp_get(dev, index, disp));
}

int
__wrap_nvkms_device_alloc(nvkms_ctx *ctx, unsigned index, nvkms_device **dev,
    char *err, size_t len)
{
	int rc = __real_nvkms_device_alloc(ctx, index, dev, err, len);

	if (rc == NVKMS_OK)
		(void)snprintf(err, len, "unused allocation message");
	return (rc);
}

const nvkms_edid *
__wrap_nvkms_connector_edid(const nvkms_connector *conn)
{
	static const nvkms_edid invalid = {
		.present = 1, .valid = 0, .size = NVKMS_EDID_BASE_BLOCK_SIZE,
	};
	static const nvkms_edid incomplete = {
		.present = 1, .valid = 1, .size = NVKMS_EDID_BASE_BLOCK_SIZE - 1,
	};
	const char *mode = getenv("NVKMS_TEST_EDID");

	if (mode == NULL)
		return (__real_nvkms_connector_edid(conn));
	return (strcmp(mode, "invalid") == 0 ? &invalid : &incomplete);
}
