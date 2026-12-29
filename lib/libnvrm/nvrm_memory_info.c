/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "nvrm_internal.h"

int
nvrm_device_memory_info(const nvrm_device *dev, uint64_t *free_bytes,
    uint64_t *total_bytes)
{
	const nvrm_backend_ops *ops;

	if (dev == NULL || free_bytes == NULL || total_bytes == NULL)
		return (NVRM_E_INVAL);
	ops = dev->ctx->ops;
	if (ops->gpu_memory == NULL || !NVRM_HAVE(dev->info.vram_size))
		return (NVRM_E_NOTSUP);
	return (ops->gpu_memory(dev->gpu, dev->info.vram_size.value == 0,
	    free_bytes, total_bytes));
}
