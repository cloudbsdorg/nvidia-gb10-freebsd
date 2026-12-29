/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include <string.h>
#include "t.h"

enum { ROWS = 3, WORDS = 517, WIDTH = WORDS * sizeof(unsigned int),
    START = sizeof(unsigned int), PITCH = WIDTH + 2 * START,
    TOTAL = PITCH * ROWS, PAD = 0xa5, BYTE = 0x36, HALF = 0x471b,
    WORD = 0x12345678 };

static void
verify(CUdeviceptr d, const void *value, size_t size)
{
	unsigned char got[TOTAL], expected[TOTAL];

	memset(expected, PAD, TOTAL);
	for (size_t row = 0; row < ROWS; row++)
		for (size_t offset = 0; offset < WIDTH; offset += size)
			memcpy(expected + row * PITCH + START + offset,
			    value, size);
	CHECK_EQ(cuMemcpyDtoH(got, d, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(memcmp(got, expected, TOTAL), 0);
}

static void
check_bounds(CUdeviceptr d, CUstream s)
{
	const unsigned char pad = PAD;

	CHECK_EQ(cuMemsetD2D8(0, PITCH, BYTE, WIDTH, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D8(d, WIDTH - 1, BYTE, WIDTH, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D16(d + 1, PITCH, HALF, WORDS, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D32(d, PITCH - 1, WORD, WORDS, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D16Async(d, PITCH, HALF, SIZE_MAX, ROWS, s),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D32Async(d, PITCH, WORD, WORDS, SIZE_MAX, s),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D8Async(d, SIZE_MAX, BYTE, WIDTH, ROWS, s),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D8(d + PITCH, PITCH, BYTE, WIDTH, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD2D8(d, PITCH, BYTE, 0, ROWS), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD2D32(d, PITCH, WORD, WORDS, 0), CUDA_SUCCESS);
	verify(d, &pad, sizeof(pad));
}

int
main(void)
{
	CUcontext ctx = NULL;
	CUstream s = NULL;
	CUdeviceptr d = 0, p;
	const unsigned char b = BYTE;
	const unsigned short h = HALF;
	const unsigned int w = WORD;

	CHECK_EQ(cuMemsetD2D8(0, PITCH, b, WIDTH, ROWS),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD2D16(0, PITCH, h, WORDS, ROWS),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(d, PAD, TOTAL), CUDA_SUCCESS);
	check_bounds(d, s);
	p = d + START;
	CHECK_EQ(cuMemsetD2D8(p, PITCH, b, WIDTH, ROWS), CUDA_SUCCESS);
	verify(d, &b, sizeof(b));
	CHECK_EQ(cuMemsetD2D16(p, PITCH, h, WIDTH / sizeof(h), ROWS),
	    CUDA_SUCCESS);
	verify(d, &h, sizeof(h));
	CHECK_EQ(cuMemsetD2D32(p, PITCH, w, WORDS, ROWS), CUDA_SUCCESS);
	verify(d, &w, sizeof(w));
	CHECK_EQ(cuMemsetD2D8Async(p, PITCH, b, WIDTH, ROWS, s), CUDA_SUCCESS);
	verify(d, &b, sizeof(b));
	CHECK_EQ(cuMemsetD2D16Async(p, PITCH, h, WIDTH / sizeof(h), ROWS, s),
	    CUDA_SUCCESS);
	verify(d, &h, sizeof(h));
	CHECK_EQ(cuMemsetD2D32Async(p, PITCH, w, WORDS, ROWS, s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_SUCCESS);
	verify(d, &w, sizeof(w));
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD2D8Async(p, PITCH, b, WIDTH, ROWS, s),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD2D32(p, PITCH, w, WORDS, ROWS),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("pitched fills"));
}
