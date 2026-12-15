/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * libnvidia-ml, the start and the stop of the library, the words of a return
 * code and the version strings.  nvmlInit_v2 and nvmlShutdown count, as the
 * real library does: the devices are enumerated by the first start and
 * released by the last stop.
 */
#include <stdio.h>
#include <string.h>

#include "nvml_internal.h"

struct nvml_state nvml_state = {
	.lock = PTHREAD_MUTEX_INITIALIZER,
};

/* The words of each code the library returns; a code not here is "Unknown
 * Error", as NVML says. */
static const struct {
	nvmlReturn_t code;
	const char *words;
} nvml_words[] = {
	{ NVML_SUCCESS, "Success" },
	{ NVML_ERROR_UNINITIALIZED, "Uninitialized" },
	{ NVML_ERROR_INVALID_ARGUMENT, "Invalid Argument" },
	{ NVML_ERROR_NOT_SUPPORTED, "Not Supported" },
	{ NVML_ERROR_NO_PERMISSION, "Insufficient Permissions" },
	{ NVML_ERROR_ALREADY_INITIALIZED, "Already Initialized" },
	{ NVML_ERROR_NOT_FOUND, "Not Found" },
	{ NVML_ERROR_INSUFFICIENT_SIZE, "Insufficient Size" },
	{ NVML_ERROR_DRIVER_NOT_LOADED, "Driver Not Loaded" },
	{ NVML_ERROR_LIBRARY_NOT_FOUND, "NVML Shared Library Not Found" },
	{ NVML_ERROR_FUNCTION_NOT_FOUND, "Function Not Found" },
	{ NVML_ERROR_GPU_IS_LOST, "GPU is lost" },
	{ NVML_ERROR_OPERATING_SYSTEM, "The operating system has blocked the request" },
	{ NVML_ERROR_LIB_RM_VERSION_MISMATCH, "RM has detected an NVML/RM version mismatch" },
	{ NVML_ERROR_MEMORY, "Insufficient Memory" },
	{ NVML_ERROR_UNKNOWN, "Unknown Error" },
};

const char *
nvmlErrorString(nvmlReturn_t result)
{
	size_t i;

	for (i = 0; i < sizeof(nvml_words) / sizeof(nvml_words[0]); i++)
		if (nvml_words[i].code == result)
			return (nvml_words[i].words);
	return ("Unknown Error");
}

/* Time: O(length of the text).  Space: O(1). */
nvmlReturn_t
nvml_copy_string(const char *text, char *buffer, unsigned int length)
{
	size_t n = strlen(text);

	if (buffer == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	if (n + 1 > length)
		return (NVML_ERROR_INSUFFICIENT_SIZE);
	memcpy(buffer, text, n + 1);
	return (NVML_SUCCESS);
}

/* Enumerate the devices into the state, under the lock.  No GPU is not a
 * failure: the library starts with a count of 0. */
static nvmlReturn_t
enumerate_locked(void)
{
	const struct nvml_nvrm_api *api;
	nvmlReturn_t result = nvml_nvrm_load(&api);
	char message[256];
	nvrm_enum_opts options;
	unsigned i;

	if (result != NVML_SUCCESS)
		return (result);
	memset(&options, 0, sizeof(options));
	if (api->enumerate(&nvml_state.ctx, &options, message,
	    sizeof(message)) != NVRM_OK)
		return (NVML_ERROR_DRIVER_NOT_LOADED);
	nvml_state.count = api->device_count(nvml_state.ctx);
	if (nvml_state.count > NVRM_MAX_GPUS)
		nvml_state.count = NVRM_MAX_GPUS;
	for (i = 0; i < nvml_state.count; i++) {
		nvml_state.devices[i].index = i;
		nvml_state.devices[i].device =
		    api->device_get(nvml_state.ctx, i);
	}
	return (NVML_SUCCESS);
}

nvmlReturn_t
nvmlInitWithFlags(unsigned int flags)
{
	nvmlReturn_t result = NVML_SUCCESS;

	if ((flags & ~(unsigned int)(NVML_INIT_FLAG_NO_GPUS |
	    NVML_INIT_FLAG_NO_ATTACH)) != 0)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	/* NVML_INIT_FLAG_NO_GPUS: start with no device and without libnvrm. */
	if (nvml_state.started == 0 && (flags & NVML_INIT_FLAG_NO_GPUS) == 0)
		result = enumerate_locked();
	if (result == NVML_SUCCESS)
		nvml_state.started++;
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlInit_v2(void)
{
	return (nvmlInitWithFlags(0));
}

nvmlReturn_t
nvmlShutdown(void)
{
	const struct nvml_nvrm_api *api;
	nvmlReturn_t result = NVML_SUCCESS;

	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0) {
		result = NVML_ERROR_UNINITIALIZED;
	} else if (--nvml_state.started == 0) {
		if (nvml_state.ctx != NULL && nvml_nvrm_load(&api) == NVML_SUCCESS)
			api->close(nvml_state.ctx);
		nvml_state.ctx = NULL;
		nvml_state.count = 0;
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlSystemGetNVMLVersion(char *version, unsigned int length)
{
	return (nvml_copy_string(NVML_NATIVE_VERSION_STRING, version, length));
}

nvmlReturn_t
nvmlSystemGetDriverVersion(char *version, unsigned int length)
{
	const struct nvml_nvrm_api *api;
	nvmlReturn_t result;

	if (version == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0) {
		result = NVML_ERROR_UNINITIALIZED;
	} else if ((result = nvml_nvrm_load(&api)) == NVML_SUCCESS) {
		const nvrm_version *v = api->driver_version(nvml_state.ctx);

		result = v != NULL && v->available ?
		    nvml_copy_string(v->string, version, length) :
		    NVML_ERROR_NOT_SUPPORTED;
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}
