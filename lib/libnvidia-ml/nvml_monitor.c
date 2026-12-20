/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvml_internal.h"

/* Both monitor interfaces report utilization as a percentage. */
#define NVML_UTILIZATION_MAX_PERCENT 100u

static nvmlReturn_t
monitor_result(int result)
{
	switch (result) {
	case NVRM_OK:
		return (NVML_SUCCESS);
	case NVRM_E_NOTSUP:
		return (NVML_ERROR_NOT_SUPPORTED);
	case NVRM_E_DENIED:
		return (NVML_ERROR_NO_PERMISSION);
	case NVRM_E_LOST:
		return (NVML_ERROR_GPU_IS_LOST);
	default:
		return (NVML_ERROR_UNKNOWN);
	}
}

/* Resolve a handle under the state lock, without reading through it. */
static nvrm_device *
monitor_device(nvmlDevice_t device)
{
	for (unsigned i = 0; i < nvml_state.count; i++) {
		if (device == &nvml_state.devices[i])
			return (nvml_state.devices[i].device);
	}
	return (NULL);
}

static nvmlReturn_t
monitor_query_locked(nvmlDevice_t device, nvrm_monitor_stats *stats)
{
	const struct nvml_nvrm_api *api;
	nvrm_device *native;
	nvmlReturn_t result;

	if (nvml_state.started == 0)
		return (NVML_ERROR_UNINITIALIZED);
	native = monitor_device(device);
	if (native == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	result = nvml_nvrm_load(&api);
	if (result != NVML_SUCCESS)
		return (result);
	if (api->monitor_query == NULL)
		return (NVML_ERROR_NOT_SUPPORTED);
	return (monitor_result(api->monitor_query(native, stats)));
}

static nvmlReturn_t
monitor_query(nvmlDevice_t device, nvrm_monitor_stats *stats)
{
	nvmlReturn_t result;

	pthread_mutex_lock(&nvml_state.lock);
	result = monitor_query_locked(device, stats);
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlDeviceGetMemoryInfo(nvmlDevice_t device, nvmlMemory_t *memory)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (device == NULL || memory == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	result = monitor_query(device, &stats);
	if (result != NVML_SUCCESS)
		return (result);
	if (!NVRM_HAVE(stats.memory_total) || !NVRM_HAVE(stats.memory_free) ||
	    !NVRM_HAVE(stats.memory_used))
		return (NVML_ERROR_NOT_SUPPORTED);
	*memory = (nvmlMemory_t) {
		.total = stats.memory_total.value,
		.free = stats.memory_free.value,
		.used = stats.memory_used.value,
	};
	return (NVML_SUCCESS);
}

nvmlReturn_t
nvmlDeviceGetUtilizationRates(nvmlDevice_t device, nvmlUtilization_t *utilization)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;
	const nvrm_u64 *gpu = &stats.utilization[NVRM_ENGINE_GRAPHICS];
	const nvrm_u64 *memory = &stats.utilization[NVRM_ENGINE_MEMORY];

	if (device == NULL || utilization == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	result = monitor_query(device, &stats);
	if (result != NVML_SUCCESS)
		return (result);
	if (!NVRM_HAVE(*gpu) || !NVRM_HAVE(*memory))
		return (NVML_ERROR_NOT_SUPPORTED);
	if (gpu->value > NVML_UTILIZATION_MAX_PERCENT ||
	    memory->value > NVML_UTILIZATION_MAX_PERCENT)
		return (NVML_ERROR_UNKNOWN);
	*utilization = (nvmlUtilization_t) {
		.gpu = (unsigned int)gpu->value,
		.memory = (unsigned int)memory->value,
	};
	return (NVML_SUCCESS);
}
