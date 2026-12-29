/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the calls of libnvrm: the library is loaded when the
 * provider is first used, so a program that only wants the synthetic devices
 * does not need it.  The table of calls, the binding a test uses and the
 * translation of a libnvrm failure into a CUDA result live here.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"

/* The calls of libnvrm.  They are filled when the provider is first used. */
cuda_nvrm_api cuda_nvrm_calls;
int cuda_nvrm_calls_ready;

/* The library the provider loads.  The name may be another one for a site
 * that installs the library under another name; the tests use it to have
 * the library missing.  A process that runs with another's privilege
 * (issetugid) does not take a library from its environment: the name of the
 * environment is ignored and the default library is the one loaded. */
const char *
cuda_nvrm_library_name(void)
{
	const char *name = getenv("CUDA_NATIVE_NVRM_LIBRARY");

	if (issetugid())
		return (NVRM_LIBRARY);
	return (name != NULL && *name != '\0' ? name : NVRM_LIBRARY);
}

/* Load the library and fill the table.  A symbol the library does not have
 * is a failure: the provider never calls a function it could not resolve.
 * The table is filled once; a second call says the table is ready. */
static int
nvrm_load(void)
{
	const char *library = cuda_nvrm_library_name();
	char text[256];
	void *handle;
	int failed = 0;

	if (cuda_nvrm_calls_ready)
		return (0);
	handle = dlopen(library, RTLD_LAZY | RTLD_LOCAL);
	if (handle == NULL) {
		snprintf(text, sizeof(text), "the native library %s could not "
		    "be loaded: it is not installed", library);
		cuda_reason_set(text);
		return (-1);
	}
#define	BIND(field, type, name) do {					\
	cuda_nvrm_calls.field = (type)dlsym(handle, name);		\
	if (cuda_nvrm_calls.field == NULL)				\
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
	BIND(client_open, int (*)(const nvrm_device *, const nvrm_open_opts *,
	    nvrm_client **, char *, size_t), "nvrm_client_open");
	BIND(client_close, void (*)(nvrm_client *), "nvrm_client_close");
	BIND(client_errmsg, const char *(*)(const nvrm_client *),
	    "nvrm_client_errmsg");
	BIND(va_reserve, int (*)(nvrm_client *, const nvrm_va_params *,
	    uint64_t *), "nvrm_va_reserve");
	BIND(va_release, int (*)(nvrm_client *, uint64_t), "nvrm_va_release");
	BIND(mem_alloc, int (*)(nvrm_client *, const nvrm_mem_params *,
	    nvrm_mem **), "nvrm_mem_alloc");
	BIND(mem_free, void (*)(nvrm_mem *), "nvrm_mem_free");
	BIND(mem_info_get, int (*)(const nvrm_mem *, nvrm_mem_info *),
	    "nvrm_mem_info_get");
	BIND(mem_map_gpu, int (*)(nvrm_mem *, const nvrm_gpu_map_params *),
	    "nvrm_mem_map_gpu");
	BIND(mem_unmap_gpu, int (*)(nvrm_mem *, uint64_t),
	    "nvrm_mem_unmap_gpu");
	BIND(mem_map_cpu, int (*)(nvrm_mem *, unsigned, void **),
	    "nvrm_mem_map_cpu");
	BIND(mem_unmap_cpu, int (*)(nvrm_mem *), "nvrm_mem_unmap_cpu");
	BIND(mem_read, int (*)(nvrm_mem *, uint64_t, void *, size_t),
	    "nvrm_mem_read");
	BIND(mem_write, int (*)(nvrm_mem *, uint64_t, const void *, size_t),
	    "nvrm_mem_write");
	BIND(cap_name, const char *(*)(unsigned), "nvrm_cap_name");
	BIND(library_version, const nvrm_version *(*)(void),
	    "nvrm_library_version");
#undef	BIND
	/* This query is optional so older libnvrm builds still open devices. */
	cuda_nvrm_calls.device_memory_info = (int (*)(const nvrm_device *,
	    uint64_t *, uint64_t *))dlsym(handle, "nvrm_device_memory_info");
	if (failed) {
		cuda_reason_set("the native library does not have the calls "
		    "this provider needs: it is another version");
		dlclose(handle);
		return (-1);
	}
	cuda_nvrm_calls_ready = 1;
	return (0);
}

/* Load libnvrm for one of its interfaces (the compute calls, the semaphore
 * calls) and bind the calls of it with bind().  A library that cannot be
 * loaded, or that lacks a call, leaves the interface unbound and says why;
 * clear() puts the interface back as it was.  The caller holds the lock of
 * the interface.  0 when it is bound. */
int
cuda_nvrm_load_interface(int *ready, int (*bind)(void *handle),
    void (*clear)(void), const char *missing)
{
	char text[256];
	void *handle;

	if (*ready)
		return (0);
	handle = dlopen(cuda_nvrm_library_name(), RTLD_LAZY | RTLD_LOCAL);
	if (handle == NULL) {
		snprintf(text, sizeof(text), "could not load %s: %s",
		    cuda_nvrm_library_name(), dlerror());
		cuda_reason_set(text);
		return (-1);
	}
	if (bind(handle) != 0) {
		clear();
		dlclose(handle);
		cuda_reason_set(missing);
		return (-1);
	}
	*ready = 1;
	return (0);
}

void
cudaNvrmBindApi(const cuda_nvrm_api *api)
{
	if (api == NULL)
		return;
	cuda_nvrm_calls = *api;
	cuda_nvrm_calls_ready = 1;
}

/* The calls are ready: either the library was loaded or the test bound
 * them. */
int
cuda_nvrm_ready(void)
{
	if (cuda_nvrm_calls_ready)
		return (0);
	return (nvrm_load());
}

/* The result of a call of libnvrm, as a CUDA result.  The reason of the
 * failure is the message of the library. */
CUresult
cuda_nvrm_result(int rc, const char *message)
{
	char text[256];

	if (rc == NVRM_OK)
		return (CUDA_SUCCESS);
	if (message == NULL || *message == '\0')
		message = "the resource manager refused the call";
	snprintf(text, sizeof(text), "%s", message);
	cuda_reason_set(text);
	switch (rc) {
	case NVRM_E_NOMEM:
	case NVRM_E_NOSLOT:
		return (CUDA_ERROR_OUT_OF_MEMORY);
	case NVRM_E_INVAL:
	case NVRM_E_RANGE:
	case NVRM_E_DENIED:
		return (CUDA_ERROR_INVALID_VALUE);
	case NVRM_E_NOBACKEND:
	case NVRM_E_OPEN:
	case NVRM_E_VERSION:
	case NVRM_E_NOTSUP:
		return (CUDA_ERROR_NOT_SUPPORTED);
	default:
		return (CUDA_ERROR_UNKNOWN);
	}
}
