/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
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
	ROWS = 2, COLS = 3, ELEMENT_BYTES = 3,
	SOURCE_LD = 4, DEST_LD = 3, DEVICE_LD = 5,
	DEVICE_START = 1,
	DEVICE_BYTES = (COLS * DEVICE_LD + DEVICE_START) * ELEMENT_BYTES,
	COLUMN_BYTES = ROWS * ELEMENT_BYTES,
	SOURCE_BYTES = COLS * SOURCE_LD * ELEMENT_BYTES,
	DEST_BYTES = COLS * DEST_LD * ELEMENT_BYTES,
	DENSE_BYTES = COLS * COLUMN_BYTES,
	PADDING = '.',
	DEVICE_INDEX = 0, INVALID_DIMENSION = -1
};

typedef __typeof__(&cublasSetMatrix) matrix_copy_fn;
typedef __typeof__(&cublasGetMatrix) matrix_get_fn;

struct matrix_api {
	matrix_copy_fn set;
	matrix_get_fn get;
};

static void
check_arguments(matrix_copy_fn copy, const void *src, void *dst)
{
	const void *const end = (const void *)(UINTPTR_MAX - ELEMENT_BYTES);
	void *const last = (void *)(UINTPTR_MAX - ELEMENT_BYTES);

	CHECK(copy(INVALID_DIMENSION, COLS, ELEMENT_BYTES, src, SOURCE_LD,
	    dst, DEST_LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, INVALID_DIMENSION, ELEMENT_BYTES, src, SOURCE_LD,
	    dst, DEST_LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, 0, src, SOURCE_LD, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, 0, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, SOURCE_LD, dst,
	    INVALID_DIMENSION) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, ROWS - 1, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, SOURCE_LD, dst, ROWS - 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, NULL, SOURCE_LD, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, SOURCE_LD, NULL, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, INT_MAX, INT_MAX, src, INT_MAX, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, INT_MAX, INT_MAX, src, ROWS, dst, INT_MAX) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, end, SOURCE_LD, dst, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(ROWS, COLS, ELEMENT_BYTES, src, SOURCE_LD, last, DEST_LD) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(copy(0, COLS, ELEMENT_BYTES, NULL, SOURCE_LD, NULL, DEST_LD) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(copy(ROWS, 0, ELEMENT_BYTES, NULL, SOURCE_LD, NULL, DEST_LD) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
check_padded_copy(const struct matrix_api *api, CUdeviceptr device)
{
	const unsigned char source[] = "abcdef______ghijkl______mnopqr______";
	const unsigned char expected[] = "abcdef...ghijkl...mnopqr...";
	unsigned char contents[DEVICE_BYTES], pristine[DEVICE_BYTES];
	unsigned char target[DEST_BYTES];
	const size_t device_offset = DEVICE_START * ELEMENT_BYTES;
	const size_t device_pitch = DEVICE_LD * ELEMENT_BYTES;
	void *const start = (void *)(uintptr_t)(device + device_offset);
	void *const last = (void *)(uintptr_t)(device + DEVICE_BYTES - COLUMN_BYTES);

	_Static_assert(sizeof(source) - 1 == SOURCE_BYTES, "source shape");
	_Static_assert(sizeof(expected) - 1 == DEST_BYTES, "target shape");
	memset(pristine, PADDING, sizeof(pristine));
	memset(target, PADDING, sizeof(target));
	CHECK(cuMemcpyHtoD(device, pristine, sizeof(pristine)) == CUDA_SUCCESS);
	check_arguments(api->set, source, start);
	check_arguments(api->get, start, target);

	/* The first column fits at last, and the remaining columns run off
	 * the allocation. Neither direction may leave a partial copy. */
	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, source, SOURCE_LD, last,
	    DEVICE_LD) == CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, last, DEVICE_LD, target,
	    DEST_LD) == CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(cuMemcpyDtoH(contents, device, sizeof(contents)) == CUDA_SUCCESS);
	CHECK(memcmp(contents, pristine, sizeof(contents)) == 0);
	for (size_t i = 0; i < sizeof(target); i++)
		CHECK(target[i] == PADDING);

	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, source, SOURCE_LD, start,
	    DEVICE_LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(cuMemcpyDtoH(contents, device, sizeof(contents)) == CUDA_SUCCESS);
	for (size_t i = 0; i < sizeof(contents); i++) {
		if (i >= device_offset && (i - device_offset) % device_pitch <
		    COLUMN_BYTES) {
			const size_t at = i - device_offset;
			const size_t column = at / device_pitch;

			CHECK(contents[i] == source[column * SOURCE_LD *
			    ELEMENT_BYTES + at % device_pitch]);
		} else {
			CHECK(contents[i] == PADDING);
		}
	}
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, start, DEVICE_LD, target,
	    DEST_LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(target, expected, sizeof(target)) == 0);
}

static void
check_dense_and_pinned(const struct matrix_api *api, CUdeviceptr device)
{
	const unsigned char data[] = "abcdefghijklmnopqr";
	unsigned char *source, *target;
	void *const gpu = (void *)(uintptr_t)device;

	_Static_assert(sizeof(data) - 1 == DENSE_BYTES, "dense shape");
	CHECK(cuMemAllocHost((void **)&source, DENSE_BYTES) == CUDA_SUCCESS);
	CHECK(cuMemAllocHost((void **)&target, DENSE_BYTES) == CUDA_SUCCESS);
	memcpy(source, data, DENSE_BYTES);
	memset(target, PADDING, DENSE_BYTES);

	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, source + ELEMENT_BYTES, ROWS,
	    gpu, ROWS) == CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, gpu, ROWS,
	    target + ELEMENT_BYTES, ROWS) == CUBLAS_STATUS_MAPPING_ERROR);
	for (size_t i = 0; i < DENSE_BYTES; i++)
		CHECK(target[i] == PADDING);

	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, source, ROWS, gpu, ROWS) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, gpu, ROWS, target, ROWS) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(target, data, DENSE_BYTES) == 0);
	CHECK(cuMemFreeHost(source) == CUDA_SUCCESS);
	CHECK(cuMemFreeHost(target) == CUDA_SUCCESS);
}

static void
check_disjoint_columns(const struct matrix_api *api, CUdevice device)
{
	enum { REGIONS = 2, GAP_REGIONS = 1, RESERVED_REGIONS = REGIONS + GAP_REGIONS };
	const CUmemAllocationProp prop = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.requestedHandleTypes = CU_MEM_HANDLE_TYPE_NONE,
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = device }
	};
	CUmemAccessDesc access = {
		.location = prop.location, .flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE
	};
	const unsigned char original[] = "abcdefghijkl";
	const unsigned char replacement[] = "mnopqrstuvwx";
	unsigned char output[sizeof(original) - 1];
	CUmemGenericAllocationHandle allocations[REGIONS];
	CUdeviceptr base;
	size_t granularity;
	int enabled;

	CHECK(cuDeviceGetAttribute(&enabled,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device) ==
	    CUDA_SUCCESS);
	if (enabled == 0)
		return;
	CHECK(cuMemGetAllocationGranularity(&granularity, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM) == CUDA_SUCCESS);
	CHECK(granularity <= SIZE_MAX / RESERVED_REGIONS);
	const size_t pitch = (GAP_REGIONS + 1) * granularity;
	CHECK(pitch <= INT_MAX);
	const int ld = (int)pitch;
	const int rows = (int)(sizeof(output) / REGIONS);
	const size_t reserved = RESERVED_REGIONS * granularity;

	CHECK(cuMemAddressReserve(&base, reserved, 0, 0, 0) == CUDA_SUCCESS);
	for (size_t i = 0; i < REGIONS; i++) {
		const CUdeviceptr address = base + i * pitch;

		CHECK(cuMemCreate(&allocations[i], granularity, &prop, 0) ==
		    CUDA_SUCCESS);
		CHECK(cuMemMap(address, granularity, 0, allocations[i], 0) ==
		    CUDA_SUCCESS);
		CHECK(cuMemSetAccess(address, granularity, &access, 1) ==
		    CUDA_SUCCESS);
	}
	void *const gpu = (void *)(uintptr_t)base;

	CHECK(api->set(rows, REGIONS, sizeof(original[0]), original, rows, gpu, ld) ==
	    CUBLAS_STATUS_SUCCESS);
	access.flags = CU_MEM_ACCESS_FLAGS_PROT_READ;
	CHECK(cuMemSetAccess(base + pitch, granularity, &access, 1) ==
	    CUDA_SUCCESS);
	CHECK(api->set(rows, REGIONS, sizeof(replacement[0]), replacement, rows,
	    gpu, ld) == CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(rows, REGIONS, sizeof(output[0]), gpu, ld, output, rows) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(output, original, sizeof(output)) == 0);

	CHECK(cuMemUnmap(base + pitch, granularity) == CUDA_SUCCESS);
	memcpy(output, replacement, sizeof(output));
	CHECK(api->get(rows, REGIONS, sizeof(output[0]), gpu, ld, output, rows) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(memcmp(output, replacement, sizeof(output)) == 0);
	CHECK(cuMemUnmap(base, granularity) == CUDA_SUCCESS);
	for (size_t i = 0; i < REGIONS; i++)
		CHECK(cuMemRelease(allocations[i]) == CUDA_SUCCESS);
	CHECK(cuMemAddressFree(base, reserved) == CUDA_SUCCESS);
}

static void
check_mapping(const struct matrix_api *api, CUdeviceptr device)
{
	unsigned char host[DENSE_BYTES];
	void *const gpu = (void *)(uintptr_t)device;

	memset(host, PADDING, sizeof(host));
	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, host, ROWS, host, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, host, ROWS, host, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, gpu, ROWS, gpu, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, gpu, ROWS, gpu, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(cuCtxSetCurrent(NULL) == CUDA_SUCCESS);
	CHECK(api->set(ROWS, COLS, ELEMENT_BYTES, host, ROWS, gpu, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
	CHECK(api->get(ROWS, COLS, ELEMENT_BYTES, gpu, ROWS, host, ROWS) ==
	    CUBLAS_STATUS_MAPPING_ERROR);
}

int
main(int argc, char *argv[])
{
	CUcontext context;
	CUdevice selected;
	CUdeviceptr allocation;
	void *lib, *runtime_memory;

	CHECK(argc == 2);
	lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	if (lib == NULL) {
		fprintf(stderr, "%s\n", dlerror());
		return (EXIT_FAILURE);
	}
	const struct matrix_api api = {
		.set = (matrix_copy_fn)dlsym(lib, "cublasSetMatrix"),
		.get = (matrix_get_fn)dlsym(lib, "cublasGetMatrix")
	};

	CHECK(api.set != NULL && api.get != NULL);
	CHECK(cuInit(0) == CUDA_SUCCESS);
	CHECK(cuDeviceGet(&selected, DEVICE_INDEX) == CUDA_SUCCESS);
	CHECK(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, selected) == CUDA_SUCCESS);
	CHECK(cuCtxSetCurrent(context) == CUDA_SUCCESS);
	CHECK(cuMemAlloc(&allocation, DEVICE_BYTES) == CUDA_SUCCESS);
	check_padded_copy(&api, allocation);
	check_dense_and_pinned(&api, allocation);
	check_disjoint_columns(&api, selected);
	check_mapping(&api, allocation);
	CHECK(cuCtxSetCurrent(context) == CUDA_SUCCESS);
	CHECK(cuMemFree(allocation) == CUDA_SUCCESS);
	CHECK(cuCtxDestroy(context) == CUDA_SUCCESS);

	CHECK(cudaMalloc(&runtime_memory, DEVICE_BYTES) == cudaSuccess);
	check_padded_copy(&api, (CUdeviceptr)(uintptr_t)runtime_memory);
	CHECK(cudaFree(runtime_memory) == cudaSuccess);
	CHECK(dlclose(lib) == 0);
	puts("cublasSetMatrix and cublasGetMatrix passed");
	return (EXIT_SUCCESS);
}
