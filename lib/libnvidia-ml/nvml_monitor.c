/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * libnvidia-ml, what a device is doing now: the 14 monitoring calls btop makes
 * (with the three unversioned names in nvml_alias.c they are its 17).  Each
 * call reads one snapshot from the monitor of libnvrm and returns the value of
 * the member that holds it.  A member with a reason is never turned into a
 * number: no sample yet is NVML_ERROR_NO_DATA, a read the driver failed is
 * NVML_ERROR_UNKNOWN, anything else NVML_ERROR_NOT_SUPPORTED.  The shutdown
 * temperature and the PCIe throughput have no member at all, so a valid
 * selector for them is NVML_ERROR_NOT_SUPPORTED.
 */
#include <limits.h>
#include <string.h>

#include "nvml_internal.h"

/* Utilization is a percentage of the sample period. */
#define NVML_UTILIZATION_MAX_PERCENT 100u

/* The selectors each call takes are the last of their enumeration plus one. */
#define NVML_THRESHOLD_SELECTORS (NVML_TEMPERATURE_THRESHOLD_GPU_MAX + 1)
#define NVML_PCIE_COUNTER_SELECTORS (NVML_PCIE_UTIL_RX_BYTES + 1)
#define NVML_TEMPERATURE_SELECTORS (NVML_TEMPERATURE_GPU + 1)

/* Is the handle one this library gave out?  The devices are one array in the
 * state, so it is an element of it.  Under the lock.
 *
 * The handle is checked against the array before it is read: a handle the
 * library did not give out may be any pointer, and reading it would fault
 * where the answer is an error code. */
static int
handle_known(nvmlDevice_t device)
{
	uintptr_t offset;

	if (device == NULL)
		return (0);
	if ((uintptr_t)device < (uintptr_t)nvml_state.devices)
		return (0);
	offset = (uintptr_t)device - (uintptr_t)nvml_state.devices;
	if (offset % sizeof(nvml_state.devices[0]) != 0 ||
	    offset / sizeof(nvml_state.devices[0]) >= nvml_state.count)
		return (0);
	return (device->device != NULL);
}

/* The NVML code for a member of the monitor. */
static nvmlReturn_t
member_code(const nvrm_u64 *member)
{
	if (NVRM_HAVE(*member))
		return (NVML_SUCCESS);
	switch (member->reason) {
	case NVRM_R_NO_SAMPLE:
		return (NVML_ERROR_NO_DATA);
	case NVRM_R_RM_FAILED:
	case NVRM_R_OS_CALL_FAILED:
		return (NVML_ERROR_UNKNOWN);
	default:
		return (NVML_ERROR_NOT_SUPPORTED);
	}
}

/* The value of a member as an unsigned int, or the code that says it has none.
 * A value that does not fit is NVML_ERROR_UNKNOWN, not a cut number. */
static nvmlReturn_t
member_uint(const nvrm_u64 *member, unsigned int *out)
{
	nvmlReturn_t result = member_code(member);

	if (result != NVML_SUCCESS)
		return (result);
	if (member->value > UINT_MAX)
		return (NVML_ERROR_UNKNOWN);
	*out = (unsigned int)member->value;
	return (NVML_SUCCESS);
}

/* The state of the library and the handle, with the lock held. */
static nvmlReturn_t
check_locked(nvmlDevice_t device)
{
	if (nvml_state.started == 0)
		return (NVML_ERROR_UNINITIALIZED);
	if (!handle_known(device))
		return (NVML_ERROR_INVALID_ARGUMENT);
	return (NVML_SUCCESS);
}

/* The state of the library and the handle, without a read of the driver. */
static nvmlReturn_t
check_handle(nvmlDevice_t device)
{
	nvmlReturn_t result;

	pthread_mutex_lock(&nvml_state.lock);
	result = check_locked(device);
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

/* The NVML code for the answer of the monitor of libnvrm. */
static nvmlReturn_t
snapshot_code(int rc)
{
	switch (rc) {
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

/* One snapshot of the device the handle names.  Time: one monitor query. */
static nvmlReturn_t
snapshot(nvmlDevice_t device, nvrm_monitor_stats *stats)
{
	const struct nvml_nvrm_api *api;
	nvmlReturn_t result;
	int rc;

	pthread_mutex_lock(&nvml_state.lock);
	if ((result = check_locked(device)) == NVML_SUCCESS &&
	    (result = nvml_nvrm_load(&api)) == NVML_SUCCESS) {
		if (api->monitor_query == NULL) {
			result = NVML_ERROR_NOT_SUPPORTED;
		} else {
			memset(stats, 0, sizeof(*stats));
			rc = api->monitor_query(device->device, stats);
			result = snapshot_code(rc);
		}
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlDeviceGetUtilizationRates(nvmlDevice_t device, nvmlUtilization_t *utilization)
{
	nvrm_monitor_stats stats;
	nvmlUtilization_t value;
	nvmlReturn_t result;

	if (utilization == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	if ((result = member_uint(&stats.utilization[NVRM_ENGINE_GRAPHICS],
	    &value.gpu)) != NVML_SUCCESS ||
	    (result = member_uint(&stats.utilization[NVRM_ENGINE_MEMORY],
	    &value.memory)) != NVML_SUCCESS)
		return (result);
	/* A sample past 100 percent is a broken answer, not a number to pass on. */
	if (value.gpu > NVML_UTILIZATION_MAX_PERCENT ||
	    value.memory > NVML_UTILIZATION_MAX_PERCENT)
		return (NVML_ERROR_UNKNOWN);
	*utilization = value;
	return (NVML_SUCCESS);
}

nvmlReturn_t
nvmlDeviceGetMemoryInfo(nvmlDevice_t device, nvmlMemory_t *memory)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (memory == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	if ((result = member_code(&stats.memory_total)) != NVML_SUCCESS ||
	    (result = member_code(&stats.memory_free)) != NVML_SUCCESS ||
	    (result = member_code(&stats.memory_used)) != NVML_SUCCESS)
		return (result);
	memory->total = stats.memory_total.value;
	memory->free = stats.memory_free.value;
	memory->used = stats.memory_used.value;
	return (NVML_SUCCESS);
}

nvmlReturn_t
nvmlDeviceGetPowerState(nvmlDevice_t device, nvmlPstates_t *pState)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (pState == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS ||
	    (result = member_code(&stats.pstate)) != NVML_SUCCESS)
		return (result);
	*pState = stats.pstate.value <= NVML_PSTATE_15 ?
	    (nvmlPstates_t)stats.pstate.value : NVML_PSTATE_UNKNOWN;
	return (NVML_SUCCESS);
}

/* A video engine: its busy share; the monitor has no sampling period, so the
 * period is 0. */
static nvmlReturn_t
video_utilization(nvmlDevice_t device, enum nvrm_engine engine,
    unsigned int *utilization, unsigned int *samplingPeriodUs)
{
	nvrm_monitor_stats stats;
	unsigned int value;
	nvmlReturn_t result;

	if (utilization == NULL || samplingPeriodUs == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS ||
	    (result = member_uint(&stats.utilization[engine], &value)) !=
	    NVML_SUCCESS)
		return (result);
	if (value > NVML_UTILIZATION_MAX_PERCENT)
		return (NVML_ERROR_UNKNOWN);
	*utilization = value;
	*samplingPeriodUs = 0;
	return (NVML_SUCCESS);
}

nvmlReturn_t
nvmlDeviceGetEncoderUtilization(nvmlDevice_t device, unsigned int *utilization,
    unsigned int *samplingPeriodUs)
{
	return (video_utilization(device, NVRM_ENGINE_VIDEO_ENCODER,
	    utilization, samplingPeriodUs));
}

nvmlReturn_t
nvmlDeviceGetDecoderUtilization(nvmlDevice_t device, unsigned int *utilization,
    unsigned int *samplingPeriodUs)
{
	return (video_utilization(device, NVRM_ENGINE_VIDEO_DECODER,
	    utilization, samplingPeriodUs));
}

nvmlReturn_t
nvmlDeviceGetPowerUsage(nvmlDevice_t device, unsigned int *power)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (power == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	return (member_uint(&stats.power_draw, power));
}

nvmlReturn_t
nvmlDeviceGetPowerManagementLimit(nvmlDevice_t device, unsigned int *limit)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (limit == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	return (member_uint(&stats.power_limit, limit));
}

nvmlReturn_t
nvmlDeviceGetTemperature(nvmlDevice_t device, nvmlTemperatureSensors_t sensorType,
    unsigned int *temp)
{
	nvrm_monitor_stats stats;
	nvmlReturn_t result;

	if (temp == NULL || sensorType < 0 ||
	    sensorType >= NVML_TEMPERATURE_SELECTORS)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	return (member_uint(&stats.temperature_gpu, temp));
}

nvmlReturn_t
nvmlDeviceGetClockInfo(nvmlDevice_t device, nvmlClockType_t type,
    unsigned int *clock)
{
	nvrm_monitor_stats stats;
	const nvrm_u64 *member;
	nvmlReturn_t result;

	if (clock == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	switch (type) {
	case NVML_CLOCK_GRAPHICS:
	case NVML_CLOCK_SM:
		member = &stats.clock_sm;
		break;
	case NVML_CLOCK_MEM:
		member = &stats.clock_memory;
		break;
	case NVML_CLOCK_VIDEO:
		member = &stats.clock_video;
		break;
	default:
		return (NVML_ERROR_INVALID_ARGUMENT);
	}
	if ((result = snapshot(device, &stats)) != NVML_SUCCESS)
		return (result);
	return (member_uint(member, clock));
}

/* A call with a valid selector and no member behind it: the handle is still
 * checked, so a bad handle is not mistaken for a missing feature. */
static nvmlReturn_t
no_source(nvmlDevice_t device, unsigned int *out, int selector, int selectors)
{
	nvmlReturn_t result;

	if (out == NULL || selector < 0 || selector >= selectors)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if ((result = check_handle(device)) != NVML_SUCCESS)
		return (result);
	return (NVML_ERROR_NOT_SUPPORTED);
}

nvmlReturn_t
nvmlDeviceGetTemperatureThreshold(nvmlDevice_t device,
    nvmlTemperatureThresholds_t thresholdType, unsigned int *temp)
{
	return (no_source(device, temp, thresholdType,
	    NVML_THRESHOLD_SELECTORS));
}

nvmlReturn_t
nvmlDeviceGetPcieThroughput(nvmlDevice_t device, nvmlPcieUtilCounter_t counter,
    unsigned int *value)
{
	return (no_source(device, value, counter, NVML_PCIE_COUNTER_SELECTORS));
}
