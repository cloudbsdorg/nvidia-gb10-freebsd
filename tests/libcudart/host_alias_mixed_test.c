/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_alias_mixed_test.c - mixed use of the driver and the runtime, which
 * real programs do: pinned host memory made through the driver
 * (cuMemHostAlloc, device address from cuMemHostGetDevicePointer) is copied
 * through the runtime, and a volume copy (cudaMemcpy3D) names the device
 * address of pinned memory.  Every copy of the runtime treats the device
 * address of pinned memory as device memory, whoever allocated it, in both
 * directions, at an offset, with an explicit kind and with the default one.
 * The sources of libcuda and of libcudart are compiled into this program.
 */
#include <stdint.h>
#include <string.h>

enum { BYTES = 64, OFFSET = 8, SPAN = 32, ROWS = 4, WIDTH = 8, DEPTH = 2,
    VOLUME = ROWS * WIDTH * DEPTH };

#include "host_alias_calls.h"

/* A flat copy of bytes as one volume of one row. */
static cudaError_t
call_memcpy3d(void *dst, const void *src, size_t bytes, cudaMemcpyKind kind)
{
	cudaMemcpy3DParms p = {
		.srcPtr = { .ptr = (void *)(uintptr_t)src, .pitch = BYTES,
		    .xsize = BYTES, .ysize = 1 },
		.dstPtr = { .ptr = dst, .pitch = BYTES, .xsize = BYTES,
		    .ysize = 1 },
		.extent = { .width = bytes, .height = 1, .depth = 1 },
		.kind = kind
	};

	return (cudaMemcpy3D(&p));
}

/* host buffer <-> alias, at an offset, explicit and default kinds. */
static void
check_flat(copy_fn copy, void *host, void *alias, void *device)
{
	unsigned char got[BYTES];

	check_roundtrip(copy, host, alias, 11);
	/* alias <-> device memory of the runtime */
	CHECK_EQ(cudaMemset(device, 0xa5, BYTES), cudaSuccess);
	CHECK_EQ(copy(device, alias, SPAN, cudaMemcpyDeviceToDevice),
	    cudaSuccess);
	sync_all();
	memset(got, 0, sizeof(got));
	CHECK_EQ(cudaMemcpy(got, device, SPAN, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK_EQ(memcmp(got, host, SPAN), 0);
	/* contradictions with the kind stay refused */
	FAILS(copy(got, alias, SPAN, cudaMemcpyHostToHost),
	    cudaErrorInvalidMemcpyDirection);
	/* the volume copy names the contradiction as a direction error */
	FAILS(copy(alias, got, SPAN, cudaMemcpyDeviceToDevice),
	    copy == call_memcpy3d ? cudaErrorInvalidMemcpyDirection :
	    cudaErrorInvalidValue);
}

static void
check_family(const char *name, copy_fn copy, void *host, void *alias,
    void *device)
{
	(void)name;
	check_flat(copy, host, alias, device);
}

/* The memory made by the driver. */
static void
check_driver_pinned(void)
{
	static const struct { const char *name; copy_fn copy; } calls[] = {
		{ "cudaMemcpy", call_memcpy },
		{ "cudaMemcpyAsync", call_memcpy_async },
		{ "cudaMemcpy2D", call_memcpy2d },
		{ "cudaMemcpy2DAsync", call_memcpy2d_async },
		{ "cudaMemcpy3D", call_memcpy3d },
	};
	void *host = NULL, *device = NULL;
	CUdeviceptr alias = 0;

	CHECK_EQ(cudaFree(NULL), cudaSuccess);
	CHECK_EQ(cuMemHostAlloc(&host, BYTES, CU_MEMHOSTALLOC_DEVICEMAP), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0), CUDA_SUCCESS);
	CHECK_EQ(cudaMalloc(&device, BYTES), cudaSuccess);
	for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++)
		check_family(calls[i].name, calls[i].copy, host,
		    (void *)(uintptr_t)alias, device);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
}

/* The memory made by the runtime, through the volume copies. */
static void
check_runtime_pinned_volume(void)
{
	void *host = NULL, *alias = NULL, *device = NULL;

	CHECK_EQ(cudaHostAlloc(&host, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, host, 0), cudaSuccess);
	CHECK_EQ(cudaMalloc(&device, BYTES), cudaSuccess);
	check_family("cudaMemcpy3D", call_memcpy3d, host, alias, device);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cudaFreeHost(host), cudaSuccess);
}

/* A real volume: ROWS rows of WIDTH bytes in DEPTH slices, into the alias. */
static void
check_volume_shape(void)
{
	void *host = NULL, *alias = NULL;
	unsigned char in[VOLUME], got[VOLUME];
	cudaMemcpy3DParms p;

	fill(in, sizeof(in), 3);
	memset(got, 0, sizeof(got));
	CHECK_EQ(cudaHostAlloc(&host, VOLUME, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, host, 0), cudaSuccess);
	memset(host, 0, VOLUME);
	memset(&p, 0, sizeof(p));
	p.srcPtr = (cudaPitchedPtr){ .ptr = in, .pitch = WIDTH, .xsize = WIDTH,
	    .ysize = ROWS };
	p.dstPtr = (cudaPitchedPtr){ .ptr = alias, .pitch = WIDTH, .xsize = WIDTH,
	    .ysize = ROWS };
	p.extent = (cudaExtent){ .width = WIDTH, .height = ROWS, .depth = DEPTH };
	p.kind = cudaMemcpyDefault;
	CHECK_EQ(cudaMemcpy3D(&p), cudaSuccess);
	CHECK_EQ(memcmp(host, in, VOLUME), 0);
	p.srcPtr.ptr = alias;
	p.dstPtr.ptr = got;
	CHECK_EQ(cudaMemcpy3D(&p), cudaSuccess);
	CHECK_EQ(memcmp(got, in, VOLUME), 0);
	CHECK_EQ(cudaFreeHost(host), cudaSuccess);
}

int
main(int argc, char **argv)
{
	const char *only = argc > 1 ? argv[1] : "";

	setvbuf(stdout, NULL, _IONBF, 0);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&stream), cudaSuccess);
	if (strcmp(only, "volume") != 0)
		check_driver_pinned();
	if (strcmp(only, "driver") != 0) {
		check_runtime_pinned_volume();
		check_volume_shape();
	}
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	return (t_done("Mixed use of driver and runtime pinned memory"));
}
