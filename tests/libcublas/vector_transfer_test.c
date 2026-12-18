/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include <cuda_runtime_api.h>
#include <cublas_v2.h>

#define CHECK(condition) do {						\
	if (!(condition)) {						\
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,	\
		    #condition);					\
		exit(EXIT_FAILURE);					\
	}								\
} while (0)

enum {
	ELEMENTS = 3,
	HOST_STRIDE = 2,
	DEVICE_STRIDE = 3,
	HOST_SLOTS = ELEMENTS * HOST_STRIDE,
	DEVICE_SLOTS = ELEMENTS * DEVICE_STRIDE,
	DEVICE_START = 1,
	SENTINEL = -1,
	DEMONSTRATION_DEVICE = 0
};

#define DRIVER_LIBRARY_ENV "CUDA_NATIVE_DRIVER_LIBRARY"

typedef cublasStatus_t (*transfer_fn)(int, int, const void *, int, void *, int);

struct transfer_api {
	transfer_fn set;
	transfer_fn get;
};

static void *
symbol(void *lib, const char *name)
{
	void *result = dlsym(lib, name);

	if (result == NULL)
		fprintf(stderr, "missing export: %s\n", name);
	return (result);
}

static void
check_arguments(transfer_fn copy, const void *src, void *dst)
{
	const int width = sizeof(int);
	void *near_end = (void *)(UINTPTR_MAX - sizeof(int));

	CHECK(copy(-1, width, src, HOST_STRIDE, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, 0, src, HOST_STRIDE, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, src, 0, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, src, HOST_STRIDE, dst, -1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, NULL, HOST_STRIDE, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, src, HOST_STRIDE, NULL, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(INT_MAX, INT_MAX, src, INT_MAX, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(INT_MAX, INT_MAX, src, HOST_STRIDE, dst, INT_MAX) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, near_end, HOST_STRIDE, dst, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ELEMENTS, width, src, HOST_STRIDE, near_end, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(0, width, NULL, HOST_STRIDE, NULL, DEVICE_STRIDE) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
check_transfers(const struct transfer_api *api, CUdeviceptr device)
{
	const int source[HOST_SLOTS] = { 4, SENTINEL, 7, SENTINEL, 9, SENTINEL };
	const int dense[ELEMENTS] = { 8, 11, 13 };
	int device_contents[DEVICE_SLOTS], target[HOST_SLOTS], dense_out[ELEMENTS];
	const int width = sizeof(int);
	void *base = (void *)(uintptr_t)device;
	void *start = (void *)(uintptr_t)(device + DEVICE_START * width);
	void *last = (void *)(uintptr_t)(device + sizeof(device_contents) - width);

	for (size_t i = 0; i < DEVICE_SLOTS; i++)
		device_contents[i] = SENTINEL;
	CHECK(cuMemcpyHtoD(device, device_contents, sizeof(device_contents)) ==
	    CUDA_SUCCESS);
	for (size_t i = 0; i < HOST_SLOTS; i++)
		target[i] = SENTINEL;

	check_arguments(api->set, source, start);
	check_arguments(api->get, start, target);

	CHECK(api->set(ELEMENTS, width, source, HOST_STRIDE, start,
	    DEVICE_STRIDE) == CUBLAS_STATUS_SUCCESS);
	CHECK(cuMemcpyDtoH(device_contents, device, sizeof(device_contents)) ==
	    CUDA_SUCCESS);
	for (size_t i = 0; i < DEVICE_SLOTS; i++) {
		if (i >= DEVICE_START && (i - DEVICE_START) % DEVICE_STRIDE == 0)
			CHECK(device_contents[i] ==
			    source[(i - DEVICE_START) / DEVICE_STRIDE * HOST_STRIDE]);
		else
			CHECK(device_contents[i] == SENTINEL);
	}

	CHECK(api->get(ELEMENTS, width, start, DEVICE_STRIDE, target,
	    HOST_STRIDE) == CUBLAS_STATUS_SUCCESS);
	for (size_t i = 0; i < HOST_SLOTS; i++)
		CHECK(target[i] == source[i]);

	CHECK(api->set(ELEMENTS, width, dense, 1, base, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(api->get(ELEMENTS, width, base, 1, dense_out, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	for (size_t i = 0; i < ELEMENTS; i++)
		CHECK(dense_out[i] == dense[i]);

	/* Invalid GPU addresses and spans must fail through native mapping. */
	CHECK(api->set(1, width, source, 1, target, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(1, width, source, 1, target, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->set(ELEMENTS, width, dense, 1, last, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ELEMENTS, width, last, 1, dense_out, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(memcmp(dense_out, dense, sizeof(dense)) == 0);
	CHECK(api->set(1, width, base, 1, start, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(1, width, base, 1, start, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
}

static void
check_pinned_transfer(const struct transfer_api *api, CUdeviceptr device)
{
	enum {
		WIDTH = 3,
		STEP = 2,
		COUNT = 2,
		HOST_BYTES = (1 + (COUNT - 1) * STEP) * WIDTH
	};
	const unsigned char bytes[] = "abc___xyz";
	const unsigned char expected[] = "abc...xyz";
	const unsigned char padding = '.';
	unsigned char *source, *target;
	void *allocation = (void *)(uintptr_t)device;

	_Static_assert(sizeof(bytes) - 1 == HOST_BYTES, "source shape");
	_Static_assert(sizeof(expected) - 1 == HOST_BYTES, "target shape");
	CHECK(cuMemAllocHost((void **)&source, HOST_BYTES) == CUDA_SUCCESS);
	CHECK(cuMemAllocHost((void **)&target, HOST_BYTES) == CUDA_SUCCESS);
	memcpy(source, bytes, HOST_BYTES);
	memset(target, padding, HOST_BYTES);
	CHECK(api->set(COUNT, WIDTH, source, STEP, allocation, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(api->get(COUNT, WIDTH, allocation, 1, target, STEP) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(target, expected, HOST_BYTES) == 0);
	CHECK(api->get(COUNT, WIDTH, allocation, 1, target + HOST_BYTES - WIDTH,
	    STEP) == CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(memcmp(target, expected, HOST_BYTES) == 0);
	CHECK(cuMemFreeHost(source) == CUDA_SUCCESS);
	CHECK(cuMemFreeHost(target) == CUDA_SUCCESS);
}

static void
check_mapping_permissions(const struct transfer_api *api, CUdevice device)
{
	const CUmemAllocationProp prop = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.requestedHandleTypes = CU_MEM_HANDLE_TYPE_NONE,
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = device }
	};
	CUmemAccessDesc access = {
		.location = prop.location, .flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE
	};
	CUmemGenericAllocationHandle allocation;
	CUdeviceptr address;
	size_t granularity;
	int enabled, output;
	const int original = 13, replacement = 17;
	void *mapping;

	CHECK(cuDeviceGetAttribute(&enabled,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device) ==
	    CUDA_SUCCESS);
	if (enabled == 0) {
		puts("VMM permissions case skipped: device lacks VMM support");
		return;
	}
	CHECK(cuMemGetAllocationGranularity(&granularity, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM) == CUDA_SUCCESS);
	CHECK(cuMemAddressReserve(&address, granularity, 0, 0, 0) == CUDA_SUCCESS);
	CHECK(cuMemCreate(&allocation, granularity, &prop, 0) == CUDA_SUCCESS);
	CHECK(cuMemMap(address, granularity, 0, allocation, 0) == CUDA_SUCCESS);
	CHECK(cuMemSetAccess(address, granularity, &access, 1) == CUDA_SUCCESS);
	mapping = (void *)(uintptr_t)address;
	CHECK(api->set(1, sizeof(original), &original, 1, mapping, 1) ==
	    CUBLAS_STATUS_SUCCESS);

	access.flags = CU_MEM_ACCESS_FLAGS_PROT_READ;
	CHECK(cuMemSetAccess(address, granularity, &access, 1) == CUDA_SUCCESS);
	CHECK(api->set(1, sizeof(replacement), &replacement, 1, mapping, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(1, sizeof(output), mapping, 1, &output, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(output == original);

	access.flags = CU_MEM_ACCESS_FLAGS_PROT_NONE;
	CHECK(cuMemSetAccess(address, granularity, &access, 1) == CUDA_SUCCESS);
	output = SENTINEL;
	CHECK(api->get(1, sizeof(output), mapping, 1, &output, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(output == SENTINEL);

	CHECK(cuMemUnmap(address, granularity) == CUDA_SUCCESS);
	CHECK(api->get(1, sizeof(output), mapping, 1, &output, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(cuMemRelease(allocation) == CUDA_SUCCESS);
	CHECK(cuMemAddressFree(address, granularity) == CUDA_SUCCESS);
}

static void
check_strided_mapping_preflight(const struct transfer_api *api, CUdevice device)
{
	enum { REGIONS = 2 };
	const CUmemAllocationProp prop = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.requestedHandleTypes = CU_MEM_HANDLE_TYPE_NONE,
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = device }
	};
	CUmemAccessDesc access = {
		.location = prop.location, .flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE
	};
	const int initial[REGIONS] = { 19, 23 };
	const int replacement[REGIONS] = { 29, 31 };
	int output[REGIONS] = { SENTINEL, SENTINEL };
	CUmemGenericAllocationHandle physical[REGIONS];
	CUdeviceptr address;
	size_t granularity;
	int enabled;

	CHECK(cuDeviceGetAttribute(&enabled,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device) ==
	    CUDA_SUCCESS);
	if (enabled == 0)
		return;
	CHECK(cuMemGetAllocationGranularity(&granularity, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM) == CUDA_SUCCESS);
	CHECK(granularity % sizeof(int) == 0);
	CHECK(granularity / sizeof(int) <= INT_MAX);
	const int stride = granularity / sizeof(int);

	CHECK(cuMemAddressReserve(&address, REGIONS * granularity, 0, 0, 0) ==
	    CUDA_SUCCESS);
	for (size_t i = 0; i < REGIONS; i++) {
		const CUdeviceptr at = address + i * granularity;

		CHECK(cuMemCreate(&physical[i], granularity, &prop, 0) == CUDA_SUCCESS);
		CHECK(cuMemMap(at, granularity, 0, physical[i], 0) == CUDA_SUCCESS);
		CHECK(cuMemSetAccess(at, granularity, &access, 1) == CUDA_SUCCESS);
	}
	void *base = (void *)(uintptr_t)address;

	CHECK(api->set(REGIONS, sizeof(int), initial, 1, base, stride) ==
	    CUBLAS_STATUS_SUCCESS);
	access.flags = CU_MEM_ACCESS_FLAGS_PROT_READ;
	CHECK(cuMemSetAccess(address + granularity, granularity, &access, 1) ==
	    CUDA_SUCCESS);
	CHECK(api->set(REGIONS, sizeof(int), replacement, 1, base, stride) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(REGIONS, sizeof(int), base, stride, output, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(output, initial, sizeof(initial)) == 0);

	CHECK(cuMemUnmap(address + granularity, granularity) == CUDA_SUCCESS);
	memcpy(output, replacement, sizeof(output));
	CHECK(api->get(REGIONS, sizeof(int), base, stride, output, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(memcmp(output, replacement, sizeof(output)) == 0);
	CHECK(cuMemUnmap(address, granularity) == CUDA_SUCCESS);
	for (size_t i = 0; i < REGIONS; i++)
		CHECK(cuMemRelease(physical[i]) == CUDA_SUCCESS);
	CHECK(cuMemAddressFree(address, REGIONS * granularity) == CUDA_SUCCESS);
}

static void
check_driver_lookup(const struct transfer_api *api, CUdeviceptr device,
    const char *non_native)
{
	const char *configured = getenv(DRIVER_LIBRARY_ENV);
	char *saved = configured == NULL ? NULL : strdup(configured);
	void *allocation = (void *)(uintptr_t)device;
	int value = SENTINEL;

	CHECK(configured == NULL || saved != NULL);
	CHECK(setenv(DRIVER_LIBRARY_ENV, non_native, 1) == 0);
	CHECK(api->set(1, sizeof(value), &value, 1, allocation, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(setenv(DRIVER_LIBRARY_ENV, "test-driver-not-loaded.so", 1) == 0);
	CHECK(api->get(1, sizeof(value), allocation, 1, &value, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(unsetenv(DRIVER_LIBRARY_ENV) == 0);
	CHECK(api->get(1, sizeof(value), allocation, 1, &value, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	if (saved != NULL) {
		CHECK(setenv(DRIVER_LIBRARY_ENV, saved, 1) == 0);
		free(saved);
	}
}

static void
check_context(const struct transfer_api *api, CUcontext context, CUdevice device,
    CUdeviceptr address)
{
	CUcontext other;
	int host = SENTINEL;
	void *allocation = (void *)(uintptr_t)address;

	CHECK(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, device) == CUDA_SUCCESS);
	CHECK(cuCtxSetCurrent(other) == CUDA_SUCCESS);
	CHECK(api->set(1, sizeof(host), &host, 1, allocation, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(1, sizeof(host), allocation, 1, &host, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(cuCtxDestroy(other) == CUDA_SUCCESS);

	CHECK(cuCtxSetCurrent(NULL) == CUDA_SUCCESS);
	CHECK(api->set(1, sizeof(host), &host, 1, allocation, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(1, sizeof(host), allocation, 1, &host, 1) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(host == SENTINEL);
	CHECK(cuCtxSetCurrent(context) == CUDA_SUCCESS);
}

int
main(int argc, char *argv[])
{
	struct transfer_api api;
	CUcontext context;
	CUdevice device;
	CUdeviceptr driver_memory;
	void *lib, *runtime_memory;

	CHECK(argc == 2);
	lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	if (lib == NULL) {
		fprintf(stderr, "%s\n", dlerror());
		return (EXIT_FAILURE);
	}
	api.set = (transfer_fn)symbol(lib, "cublasSetVector");
	api.get = (transfer_fn)symbol(lib, "cublasGetVector");
	if (api.set == NULL || api.get == NULL)
		return (EXIT_FAILURE);

	CHECK(cuInit(0) == CUDA_SUCCESS);
	CHECK(cuDeviceGet(&device, DEMONSTRATION_DEVICE) == CUDA_SUCCESS);
	CHECK(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, device) == CUDA_SUCCESS);
	CHECK(cuCtxSetCurrent(context) == CUDA_SUCCESS);
	CHECK(cuMemAlloc(&driver_memory, DEVICE_SLOTS * sizeof(int)) == CUDA_SUCCESS);
	check_transfers(&api, driver_memory);
	check_pinned_transfer(&api, driver_memory);
	check_mapping_permissions(&api, device);
	check_strided_mapping_preflight(&api, device);
	check_driver_lookup(&api, driver_memory, argv[1]);
	check_context(&api, context, device, driver_memory);
	CHECK(cuMemFree(driver_memory) == CUDA_SUCCESS);
	CHECK(cuCtxDestroy(context) == CUDA_SUCCESS);

	CHECK(cudaMalloc(&runtime_memory, DEVICE_SLOTS * sizeof(int)) == cudaSuccess);
	check_transfers(&api, (CUdeviceptr)(uintptr_t)runtime_memory);
	CHECK(cudaFree(runtime_memory) == cudaSuccess);
	CHECK(dlclose(lib) == 0);
	puts("cublasSetVector and cublasGetVector passed");
	return (EXIT_SUCCESS);
}
