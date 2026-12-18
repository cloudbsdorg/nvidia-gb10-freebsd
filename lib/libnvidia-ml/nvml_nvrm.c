/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The library of the native driver: libnvrm is loaded when the first
 * nvmlInit needs it, so a program that never starts NVML does not need it,
 * and a host without it answers NVML_ERROR_DRIVER_NOT_LOADED instead of
 * failing to load libnvidia-ml.  A symbol it lacks is
 * NVML_ERROR_LIB_RM_VERSION_MISMATCH: the shim never calls what it could not
 * resolve.  The monitor is the exception: without it the monitor calls are
 * NVML_ERROR_NOT_SUPPORTED.
 */
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

#include "nvml_internal.h"

static struct nvml_nvrm_api nvml_calls;
static int nvml_calls_ready;
static pthread_mutex_t load_lock = PTHREAD_MUTEX_INITIALIZER;

/* The name of the library to load. */
static const char *
library_name(void)
{
	const char *name = getenv(NVML_NVRM_LIBRARY_ENV);

	if (issetugid() || name == NULL || *name == '\0')
		return (NVML_NVRM_LIBRARY);
	return (name);
}

/* Fill the table from the handle; 0 when every call resolved. */
static int
bind_calls(void *handle, struct nvml_nvrm_api *api)
{
	int failed = 0;

#define	BIND(field, type, name) do {					\
	api->field = (type)dlsym(handle, name);				\
	if (api->field == NULL)						\
		failed = 1;						\
} while (0)
	BIND(enumerate, int (*)(nvrm_ctx **, const nvrm_enum_opts *, char *,
	    size_t), "nvrm_enumerate");
	BIND(close, void (*)(nvrm_ctx *), "nvrm_close");
	BIND(device_count, unsigned (*)(const nvrm_ctx *), "nvrm_device_count");
	BIND(device_get, nvrm_device *(*)(const nvrm_ctx *, unsigned),
	    "nvrm_device_get");
	BIND(device_info_get, const nvrm_device_info *(*)(const nvrm_device *),
	    "nvrm_device_info_get");
	BIND(driver_version, const nvrm_version *(*)(const nvrm_ctx *),
	    "nvrm_driver_version");
#undef	BIND
	/* The monitor is optional: a libnvrm without it still serves the rest. */
	api->monitor_query = (int (*)(const nvrm_device *,
	    nvrm_monitor_stats *))dlsym(handle, "nvrm_monitor_query");
	return (failed);
}

/* Time: O(1) after the first call.  Space: O(1). */
nvmlReturn_t
nvml_nvrm_load(const struct nvml_nvrm_api **api)
{
	nvmlReturn_t result = NVML_SUCCESS;
	struct nvml_nvrm_api table;
	void *handle;

	pthread_mutex_lock(&load_lock);
	if (!nvml_calls_ready) {
		handle = dlopen(library_name(), RTLD_LAZY | RTLD_LOCAL);
		if (handle == NULL) {
			result = NVML_ERROR_DRIVER_NOT_LOADED;
		} else if (bind_calls(handle, &table) != 0) {
			dlclose(handle);
			result = NVML_ERROR_LIB_RM_VERSION_MISMATCH;
		} else {
			nvml_calls = table;
			nvml_calls_ready = 1;
		}
	}
	pthread_mutex_unlock(&load_lock);
	if (result == NVML_SUCCESS)
		*api = &nvml_calls;
	return (result);
}
