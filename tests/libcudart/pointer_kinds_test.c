/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * pointer_kinds_test.c - what the runtime says of a pointer and what it does
 * with it, for the memory a real program mixes: device memory, pinned host
 * memory (with its device address) and registered host memory, each made by
 * the runtime or by the driver.  cudaPointerGetAttributes (type, device, host
 * pointer, device pointer), and the copy between two devices
 * (cudaMemcpyPeer, cudaMemcpyPeerAsync) with each kind of memory.  Two
 * devices (CUDA_NATIVE_FAKE_PROFILE=gb206,gb10).  Managed memory
 * (cudaMallocManaged) is not made by this library yet: it is a red entry of
 * tests/red (runtime_api-0105).
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "stream_waiter.h"

enum { BYTES = 64, OFFSET = 8, SPAN = 24, FIRST = 0, SECOND = 1 };

static cudaStream_t stream;

static void
fill(unsigned char *out, size_t count, unsigned seed)
{
	for (size_t i = 0; i < count; i++)
		out[i] = (unsigned char)(seed + i * 7);
}

static void
expect_attributes(const void *ptr, enum cudaMemoryType type, int device,
    const void *device_pointer, const void *host_pointer)
{
	struct cudaPointerAttributes a;

	memset(&a, 0x55, sizeof(a));
	CHECK_EQ(cudaPointerGetAttributes(&a, ptr), cudaSuccess);
	CHECK_EQ(a.type, type);
	CHECK_EQ(a.device, device);
	CHECK(a.devicePointer == device_pointer);
	CHECK(a.hostPointer == host_pointer);
}

/* A kind of memory made one way: the address the host uses, the address the
 * device uses (NULL when none), the device it lives on, and its type. */
struct memory {
	const char *name;
	void *host;
	void *device;
	enum cudaMemoryType type;
	int ordinal;
};

static void
check_attributes_of(const struct memory *m)
{
	char *host = m->host, *device = m->device;

	/* the first byte and an interior byte */
	for (size_t at = 0; at <= OFFSET; at += OFFSET) {
		const void *by_host = host != NULL ? host + at : NULL;
		const void *by_device = device != NULL ? device + at : NULL;

		if (m->type == cudaMemoryTypeDevice) {
			expect_attributes(by_device, cudaMemoryTypeDevice,
			    m->ordinal, by_device, NULL);
			continue;
		}
		/* host memory is Host whichever of its two addresses is asked,
		 * and both addresses of the same byte are reported */
		expect_attributes(by_host, cudaMemoryTypeHost, m->ordinal,
		    by_device, by_host);
		if (by_device != NULL)
			expect_attributes(by_device, cudaMemoryTypeHost,
			    m->ordinal, by_device, by_host);
	}
}

static void
check_unknown(void)
{
	unsigned char plain[BYTES];
	struct cudaPointerAttributes a;

	memset(&a, 0x55, sizeof(a));
	CHECK_EQ(cudaPointerGetAttributes(&a, plain), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeUnregistered);
	CHECK_EQ(a.device, cudaInvalidDeviceId);
	CHECK(a.devicePointer == NULL);
	CHECK(a.hostPointer == plain);
	FAILS(cudaPointerGetAttributes(NULL, plain), cudaErrorInvalidValue);
}

/* Each way of making memory, with the runtime and with the driver. */
static void
check_all_attributes(void)
{
	struct memory m;
	void *p = NULL;
	CUdeviceptr d = 0, alias = 0;
	unsigned char *registered = malloc(BYTES);

	CHECK(registered != NULL);
	/* device memory, runtime */
	CHECK_EQ(cudaMalloc(&p, BYTES), cudaSuccess);
	m = (struct memory){ "cudaMalloc", NULL, p, cudaMemoryTypeDevice, FIRST };
	check_attributes_of(&m);
	CHECK_EQ(cudaFree(p), cudaSuccess);
	/* device memory, driver */
	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	m = (struct memory){ "cuMemAlloc", NULL, (void *)(uintptr_t)d,
	    cudaMemoryTypeDevice, FIRST };
	check_attributes_of(&m);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	/* pinned host memory, runtime */
	CHECK_EQ(cudaHostAlloc(&p, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&m.device, p, 0), cudaSuccess);
	m.name = "cudaHostAlloc"; m.host = p; m.type = cudaMemoryTypeHost;
	m.ordinal = FIRST;
	check_attributes_of(&m);
	CHECK_EQ(cudaFreeHost(p), cudaSuccess);
	/* pinned host memory, driver */
	CHECK_EQ(cuMemHostAlloc(&p, BYTES, CU_MEMHOSTALLOC_DEVICEMAP),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, p, 0), CUDA_SUCCESS);
	m = (struct memory){ "cuMemHostAlloc", p, (void *)(uintptr_t)alias,
	    cudaMemoryTypeHost, FIRST };
	check_attributes_of(&m);
	CHECK_EQ(cuMemFreeHost(p), CUDA_SUCCESS);
	/* registered host memory: no device address, runtime and driver */
	CHECK_EQ(cudaHostRegister(registered, BYTES, cudaHostRegisterDefault),
	    cudaSuccess);
	m = (struct memory){ "cudaHostRegister", registered, NULL,
	    cudaMemoryTypeHost, FIRST };
	check_attributes_of(&m);
	CHECK_EQ(cudaHostUnregister(registered), cudaSuccess);
	CHECK_EQ(cuMemHostRegister(registered, BYTES, 0), CUDA_SUCCESS);
	m.name = "cuMemHostRegister";
	check_attributes_of(&m);
	CHECK_EQ(cuMemHostUnregister(registered), CUDA_SUCCESS);
	/* after the release the address is nobody's again */
	check_unknown();
	free(registered);
}

/* One memory of the first device, in each way it can be made, and a
 * destination on the second device: the bytes arrive, only those. */
static void
check_peer_from(const char *name, void *source, size_t room, int device)
{
	unsigned char in[BYTES], got[BYTES], want[BYTES];
	void *destination = NULL;

	(void)name;
	fill(in, sizeof(in), 31);
	CHECK(room >= BYTES);
	CHECK_EQ(cudaSetDevice(device), cudaSuccess);
	CHECK_EQ(cudaMemcpy((char *)source + OFFSET, in, SPAN,
	    cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaSetDevice(SECOND), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&stream), cudaSuccess);
	CHECK_EQ(cudaMalloc(&destination, BYTES), cudaSuccess);
	CHECK_EQ(cudaMemset(destination, 0xa5, BYTES), cudaSuccess);
	CHECK_EQ(cudaMemcpyPeer(destination, SECOND, (char *)source + OFFSET,
	    device, SPAN), cudaSuccess);
	CHECK_EQ(cudaMemcpyPeerAsync((char *)destination + SPAN, SECOND,
	    (char *)source + OFFSET, device, SPAN, stream), cudaSuccess);
	CHECK_EQ(cudaStreamSynchronize(stream), cudaSuccess);
	memset(got, 0, sizeof(got));
	CHECK_EQ(cudaMemcpy(got, destination, BYTES, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	memset(want, 0xa5, sizeof(want));
	memcpy(want, in, SPAN);
	memcpy(want + SPAN, in, SPAN);
	CHECK_EQ(memcmp(got, want, BYTES), 0);
	/* a range that leaves the allocation is refused */
	FAILS(cudaMemcpyPeer(destination, SECOND, (char *)source + room - 4,
	    device, SPAN), cudaErrorInvalidValue);
	CHECK_EQ(cudaFree(destination), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	CHECK_EQ(cudaSetDevice(device), cudaSuccess);
}

static void
check_peer(void)
{
	void *p = NULL, *alias = NULL;
	CUdeviceptr d = 0, driver_alias = 0;
	unsigned char *registered = malloc(BYTES), got[BYTES];
	void *destination = NULL;

	CHECK(registered != NULL);
	CHECK_EQ(cudaSetDevice(FIRST), cudaSuccess);
	CHECK_EQ(cudaMalloc(&p, BYTES), cudaSuccess);
	check_peer_from("cudaMalloc", p, BYTES, FIRST);
	CHECK_EQ(cudaFree(p), cudaSuccess);
	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	check_peer_from("cuMemAlloc", (void *)(uintptr_t)d, BYTES, FIRST);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cudaHostAlloc(&p, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, p, 0), cudaSuccess);
	check_peer_from("cudaHostAlloc alias", alias, BYTES, FIRST);
	CHECK_EQ(cudaFreeHost(p), cudaSuccess);
	CHECK_EQ(cuMemHostAlloc(&p, BYTES, CU_MEMHOSTALLOC_DEVICEMAP),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&driver_alias, p, 0), CUDA_SUCCESS);
	check_peer_from("cuMemHostAlloc alias", (void *)(uintptr_t)driver_alias,
	    BYTES, FIRST);
	CHECK_EQ(cuMemFreeHost(p), CUDA_SUCCESS);
	/* registered host memory and plain host memory are not device memory */
	CHECK_EQ(cudaSetDevice(SECOND), cudaSuccess);
	CHECK_EQ(cudaMalloc(&destination, BYTES), cudaSuccess);
	CHECK_EQ(cudaHostRegister(registered, BYTES, cudaHostRegisterDefault),
	    cudaSuccess);
	FAILS(cudaMemcpyPeer(destination, SECOND, registered, FIRST, SPAN),
	    cudaErrorInvalidValue);
	FAILS(cudaMemcpyPeer(destination, SECOND, got, FIRST, SPAN),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaHostUnregister(registered), cudaSuccess);
	CHECK_EQ(cudaFree(destination), cudaSuccess);
	CHECK_EQ(cudaSetDevice(FIRST), cudaSuccess);
	free(registered);
}

int
main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	CHECK_EQ(cudaSetDevice(FIRST), cudaSuccess);
	check_all_attributes();
	check_peer();
	return (t_done("Pointer kinds: attributes and copies between devices"));
}
