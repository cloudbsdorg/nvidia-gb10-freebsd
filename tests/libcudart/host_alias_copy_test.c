/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_alias_copy_test.c - pinned host memory has an address for the host and
 * an address for the device (cudaHostGetDevicePointer).  Every copy of the
 * runtime that takes a direction treats the device address as device memory,
 * in each direction and at an offset into the allocation; memory registered
 * with cudaHostRegister is host memory; an address that belongs to nothing,
 * or to memory that was freed, is still refused.  The sources of libcuda and
 * of libcudart are compiled into this program (CUDA_NATIVE_TESTING).
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { BYTES = 64, OFFSET = 8, SPAN = 32, ROWS = 4, WIDTH = 6, PITCH = 16,
    PAD = 0xa5 };

#include "host_alias_calls.h"

/* Both directions and the device to device copy, with an offset, for each
 * kind that names a direction and for the default. */
static void
check_alias_copies(const char *name, copy_fn copy, void *host, void *alias,
    void *device)
{
	unsigned char got[BYTES], want[BYTES];

	(void)name;
	check_roundtrip(copy, host, alias, 3);
	/* the alias and device memory of the runtime, both ways */
	fill(want, sizeof(want), 90);
	memcpy(host, want, BYTES);
	CHECK_EQ(cudaMemset(device, PAD, BYTES), cudaSuccess);
	CHECK_EQ(copy((char *)device + OFFSET, (char *)alias + OFFSET, SPAN,
	    cudaMemcpyDeviceToDevice), cudaSuccess);
	sync_all();
	memset(got, 0, sizeof(got));
	CHECK_EQ(cudaMemcpy(got, device, BYTES, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK_EQ(got[OFFSET - 1], PAD);
	CHECK_EQ(memcmp(got + OFFSET, want + OFFSET, SPAN), 0);
	CHECK_EQ(copy((char *)alias, (char *)device + OFFSET, SPAN,
	    cudaMemcpyDefault), cudaSuccess);
	sync_all();
	CHECK_EQ(memcmp(host, got + OFFSET, SPAN), 0);
	/* the alias onto itself, in two halves */
	CHECK_EQ(copy((char *)alias + SPAN, alias, SPAN,
	    cudaMemcpyDeviceToDevice), cudaSuccess);
	sync_all();
	CHECK_EQ(memcmp((char *)host + SPAN, host, SPAN), 0);
	/* contradictions with the kind are refused */
	FAILS(copy(got, alias, SPAN, cudaMemcpyHostToHost),
	    cudaErrorInvalidMemcpyDirection);
	FAILS(copy(got, alias, SPAN, cudaMemcpyHostToDevice),
	    cudaErrorInvalidValue);
	FAILS(copy(alias, device, SPAN, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidMemcpyDirection);
	FAILS(copy(alias, got, SPAN, cudaMemcpyDeviceToDevice),
	    cudaErrorInvalidValue);
}

static void
check_registered(copy_fn copy, void *device)
{
	unsigned char *buffer = malloc(BYTES), got[BYTES];
	unsigned char in[BYTES];

	CHECK(buffer != NULL);
	if (buffer == NULL)
		return;
	fill(in, sizeof(in), 77);
	memcpy(buffer, in, BYTES);
	CHECK_EQ(cudaHostRegister(buffer, BYTES, cudaHostRegisterDefault),
	    cudaSuccess);
	/* registered memory is host memory: it is the host side of a copy */
	CHECK_EQ(copy((char *)device + OFFSET, buffer + OFFSET, SPAN,
	    cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(copy(buffer, (char *)device + OFFSET, SPAN,
	    cudaMemcpyDefault), cudaSuccess);
	sync_all();
	CHECK_EQ(memcmp(buffer, in + OFFSET, SPAN), 0);
	memset(got, 0, sizeof(got));
	CHECK_EQ(copy(got, device, SPAN, cudaMemcpyDeviceToHost), cudaSuccess);
	sync_all();
	FAILS(copy(buffer, device, SPAN, cudaMemcpyDeviceToDevice),
	    cudaErrorInvalidValue);
	FAILS(copy(device, buffer, SPAN, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaHostUnregister(buffer), cudaSuccess);
	free(buffer);
}

static void
check_unknown(copy_fn copy)
{
	unsigned char plain[BYTES], other[BYTES];

	memset(plain, 0, sizeof(plain));
	memset(other, 0, sizeof(other));
	/* an address that belongs to nothing is not device memory */
	FAILS(copy(plain, other, SPAN, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidValue);
	FAILS(copy(other, plain, SPAN, cudaMemcpyHostToDevice),
	    cudaErrorInvalidValue);
}

static void
check_stale_alias(void)
{
	void *host = NULL, *alias = NULL;
	unsigned char got[BYTES];

	CHECK_EQ(cudaHostAlloc(&host, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, host, 0), cudaSuccess);
	CHECK_EQ(cudaFreeHost(host), cudaSuccess);
	/* after the free the address is nobody's */
	FAILS(cudaMemcpy(got, alias, SPAN, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidValue);
}

static void
check_copy_family(const char *name, copy_fn copy)
{
	void *host = NULL, *alias = NULL, *device = NULL;

	CHECK_EQ(cudaHostAlloc(&host, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, host, 0), cudaSuccess);
	CHECK_EQ(cudaMalloc(&device, BYTES), cudaSuccess);
	check_alias_copies(name, copy, host, alias, device);
	check_registered(copy, device);
	check_unknown(copy);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cudaFreeHost(host), cudaSuccess);
}

int
main(void)
{
	/* A library that is wrong may crash: show what failed before it does. */
	setvbuf(stdout, NULL, _IONBF, 0);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&stream), cudaSuccess);
	check_copy_family("cudaMemcpy", call_memcpy);
	check_copy_family("cudaMemcpyAsync", call_memcpy_async);
	check_copy_family("cudaMemcpy2D", call_memcpy2d);
	check_copy_family("cudaMemcpy2DAsync", call_memcpy2d_async);
	check_stale_alias();
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	return (t_done("Copies that name the device address of pinned host memory"));
}
