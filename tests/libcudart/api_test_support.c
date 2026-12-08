/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_support.c - the_harness_of_the_runtime_test
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>

/* The harness is shared with the libcuda test: one copy of the checks. */
#include "../libcuda/t.h"

#define FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"

/* The wrapper clang's generated code hands to __cudaRegisterFatBinary. */
struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#define FATBIN_WRAPPER_MAGIC 0x466243b1

static const char fatbin_body[] =
    FATBIN_MAGIC
    "member kind=ptx sm=120 size=4 sha256="
    "0000000000000000000000000000000000000000000000000000000000000000\n"
    "---\nPTX!";

/* The geometry of a launch.  The C build of this test has no constructor
 * for dim3; the C++ one does. */
static dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 value;

	value.x = x;
	value.y = y;
	value.z = z;
	return (value);
}

/* The reason of the last failure must name what the runtime could not do. */
#define REASON_NAMES(text) do {						\
	const char *reason_ = cudaNativeLastFailureReason();		\
	CHECK(reason_ != NULL);						\
	if (reason_ != NULL)						\
		CHECK(strstr(reason_, (text)) != NULL);		\
} while (0)

/* ---- helpers ------------------------------------------------------------ */

/* A PTX module with the kernels of a vector add and of a launch without
 * arguments. */
static const char vadd_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry vadd(\n"
    "\t.param .u64 vadd_param_0,\n"
    "\t.param .u64 vadd_param_1,\n"
    "\t.param .u64 vadd_param_2,\n"
    "\t.param .u32 vadd_param_3\n"
    ")\n"
    ".maxntid 256, 1, 1\n"
    "{\n\tret;\n}\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n";

/* A fat binary of this SDK's container, with one member of the given kind
 * and image.  The buffer lives as long as the test. */
static const void *
make_fatbin(char *buffer, size_t size, const char *kind, const char *image)
{
	int length;

	length = snprintf(buffer, size, FATBIN_MAGIC
	    "member kind=%s sm=120 size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", kind, strlen(image));
	memcpy(buffer + length, image, strlen(image) + 1);
	return (buffer);
}

/* Register a fat binary of one member and one kernel; the handle comes back
 * (null when the registration was refused). */
static void **
register_module(struct fatbin_wrapper *wrapper, const void *fatbin,
    const void *stub, const char *device_func, const char *device_name)
{
	void **handle;

	wrapper->magic = FATBIN_WRAPPER_MAGIC;
	wrapper->version = 1;
	wrapper->data = fatbin;
	wrapper->unused = NULL;
	handle = __cudaRegisterFatBinary(wrapper);
	if (handle != NULL && stub != NULL)
		CHECK_EQ(__cudaRegisterFunction(handle, stub, device_func,
		    device_name, 1024, NULL, NULL, NULL, NULL, NULL), 0);
	return (handle);
}

/* The error of the thread is the one named, and it is cleared by the read. */
#define LAST_IS(code) do {						\
	CHECK_EQ(cudaPeekAtLastError(), (code));			\
	CHECK_EQ(cudaGetLastError(), (code));				\
	CHECK_EQ(cudaGetLastError(), cudaSuccess);			\
} while (0)

/* Every failing call must leave the caller's output alone. */
static void
check_outputs_untouched(void)
{
	void *pointer = (void *)(uintptr_t)0x1234;
	int count = 7;
	int device = 3;
	float elapsed = 1.0f;
	int blocks = 5;
	int grid = 6;
	struct cudaDeviceProp properties;
	struct cudaFuncAttributes attributes;

	memset(&properties, 0, sizeof(properties));
	memset(&attributes, 0, sizeof(attributes));

	CHECK_EQ(cudaMalloc(&pointer, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(pointer == (void *)(uintptr_t)0x1234);
	CHECK_EQ(cudaGetDeviceCount(NULL), cudaErrorInvalidValue);
	CHECK_EQ(count, 7);
	CHECK_EQ(cudaGetDevice(NULL), cudaErrorInvalidValue);
	CHECK_EQ(device, 3);
	CHECK_EQ(cudaEventElapsedTime(&elapsed, 0, 0), cudaErrorInvalidResourceHandle);
	CHECK(elapsed == 1.0f);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, NULL, 32, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(blocks, 5);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &blocks, NULL, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(grid, 6);
	CHECK_EQ(cudaGetDeviceProperties(NULL, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetDeviceProperties(&properties, -1), cudaErrorInvalidDevice);
	CHECK_EQ(cudaFuncGetAttributes(NULL, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaFuncGetAttributes(&attributes, NULL), cudaErrorInvalidValue);
}

/* A call that fails with the code, which is then the error of the thread. */
#define FAILS(call, code) do {						\
	CHECK_EQ((call), (code));					\
	LAST_IS(code);							\
} while (0)
