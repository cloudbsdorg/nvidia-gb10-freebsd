/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * libnvidia-ml, the unversioned names.  The real library exports nvmlInit,
 * nvmlDeviceGetCount and nvmlDeviceGetHandleByIndex next to the _v2 names, and
 * btop looks the plain ones up with dlsym.  Each is the _v2 call, so the
 * counting of nvmlInit and nvmlShutdown is shared.
 */
#define NVML_NO_UNVERSIONED_FUNC_DEFS
#include "nvml_internal.h"

nvmlReturn_t
nvmlInit(void)
{
	return (nvmlInit_v2());
}

nvmlReturn_t
nvmlDeviceGetCount(unsigned int *deviceCount)
{
	return (nvmlDeviceGetCount_v2(deviceCount));
}

nvmlReturn_t
nvmlDeviceGetHandleByIndex(unsigned int index, nvmlDevice_t *device)
{
	return (nvmlDeviceGetHandleByIndex_v2(index, device));
}
