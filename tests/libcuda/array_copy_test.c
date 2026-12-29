/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"

enum { ELEMENTS = 16, OFFSET = sizeof(uint32_t), BYTES = ELEMENTS * OFFSET,
    LAST = BYTES - OFFSET, SPAN = BYTES - 2 * OFFSET };

static void
bad_ranges(CUarray a, CUarray b, CUdeviceptr d, void *host)
{
	CHECK_EQ(cuMemcpyHtoA(a, 0, NULL, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoH(NULL, a, 0, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoA(a, OFFSET, host, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoH(host, a, LAST, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoA(a, LAST, d, SPAN), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoD(d, a, SIZE_MAX, OFFSET), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoA(a, 0, d + LAST, SPAN), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoD(d + LAST, a, 0, SPAN), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoA(a, LAST, b, 0, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoA(a, 0, b, LAST, BYTES), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoA(a, 0, NULL, 0, OFFSET), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyAtoH(host, NULL, 0, SPAN), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyHtoA(NULL, 0, host, SPAN), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyAtoD(d, NULL, 0, SPAN), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyDtoA(NULL, 0, d, SPAN), CUDA_ERROR_INVALID_HANDLE);
}

int
main(void)
{
	CUDA_ARRAY_DESCRIPTOR desc = {
		.Width = ELEMENTS, .Format = CU_AD_FORMAT_UNSIGNED_INT32,
		.NumChannels = 1
	};
	CUcontext ctx;
	CUarray a, b;
	CUdeviceptr d;
	unsigned char input[BYTES], output[BYTES] = { 0 }, expected[BYTES] = { 0 };

	for (size_t i = 0; i < BYTES; i++)
		input[i] = (unsigned char)i;
	CHECK_EQ(cuMemcpyHtoA(NULL, 0, input, BYTES), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAtoH(output, NULL, 0, BYTES), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuArrayCreate(&a, &desc), CUDA_SUCCESS);
	CHECK_EQ(cuArrayCreate(&b, &desc), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoA(a, 0, input, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoA(b, 0, output, BYTES), CUDA_SUCCESS);
	bad_ranges(a, b, d, input);
	CHECK_EQ(cuMemcpyAtoA(a, 1, b, 0, OFFSET), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAtoH(output, a, 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoA(a, 0, input, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(input, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoA(a, 0, input + LAST, SPAN), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoA(a, 0, input, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(input), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAtoA(b, OFFSET, a, 0, SPAN), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAtoD(d, b, 0, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoA(a, 0, d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAtoH(output, a, 0, BYTES), CUDA_SUCCESS);
	memcpy(expected + OFFSET, input, SPAN);
	CHECK_EQ(memcmp(output, expected, BYTES), 0);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuArrayDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuArrayDestroy(b), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("array transfers"));
}
