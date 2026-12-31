/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "device_target.h"

#define CHECK(call) do { \
	CUresult err = (call); \
	const char *name = "unknown"; \
	cuGetErrorName(err, &name); \
	printf("%s: %s\n", #call, name); \
	if (err != CUDA_SUCCESS) { \
		printf("  reason: %s\n", cudaNativeFailureReason()); \
		return (1); \
	} \
} while (0)

static const char kernel[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".visible .entry exercise(.param .u64 buf) {\n"
    ".reg .b64 %p; .reg .b32 %r<12>; .reg .pred %ok;\n"
    "ld.param.u64 %p,[buf];\n"
    "ld.global.v2.b32 {%r0,%r1},[%p];\n"
    "abs.s32 %r2,%r0; rem.u32 %r3,%r2,%r1;\n"
    "popc.b32 %r4,%r2; clz.b32 %r5,%r2; brev.b32 %r6,%r2;\n"
    "mov.u32 %r7,%laneid; mov.u32 %r8,%lanemask_eq; mov.u32 %r9,%lanemask_lt;\n"
    "setp.eq.u32 %ok,%r7,0; @!%ok bra done;\n"
    "st.global.v4.b32 [%p],{%r3,%r4,%r5,%r6};\n"
    "st.global.b32 [%p+16],%r8;st.global.b32 [%p+20],%r9;done: exit; }\n";

int
main(void)
{
	enum { WARP_THREADS = 32 };

	device_requires("device_ptx", DEVICE_BASE_SM, "the text is written for the targets of the chip tables from sm_75 up");
	CUdevice device;
	CUcontext context;
	CUmodule module;
	CUfunction fn;
	CUdeviceptr ptr;
	void *params[] = { &ptr };
	CUlaunchConfig config = {
	    .gridDimX = 1, .gridDimY = 1, .gridDimZ = 1,
	    .blockDimX = WARP_THREADS, .blockDimY = 1, .blockDimZ = 1 };
	/* Absolute value of -5, divisor 3, and the lane-zero masks. */
	const uint32_t expected[] = { 2, 2, 29, 0xa0000000u, 1, 0 };
	uint32_t data[sizeof(expected) / sizeof(*expected)] = { -5, 3 };
	int blocks;

	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&device, 0));
	CHECK(cuCtxCreate(&context, 0, device));
	char target[DEVICE_TARGET_TEXT];
	const char *loaded = device_ptx_text(kernel, target, sizeof(target));

	if (loaded == NULL)
		return (1);
	CHECK(cuModuleLoadData(&module, loaded));
	CHECK(cuModuleGetFunction(&fn, module, "exercise"));
	CHECK(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, fn, WARP_THREADS, 0));
	if (blocks < 1)
		return (1);
	CHECK(cuMemAlloc(&ptr, sizeof(data)));
	CHECK(cuMemcpyHtoD(ptr, data, sizeof(data)));
	CHECK(cuLaunchKernelEx(&config, fn, params, NULL));
	CHECK(cuCtxSynchronize());
	CHECK(cuMemcpyDtoH(data, ptr, sizeof(data)));
	CHECK(cuMemFree(ptr));
	CHECK(cuModuleUnload(module));
	CHECK(cuCtxDestroy(context));
	return (memcmp(data, expected, sizeof(data)) != 0);
}
