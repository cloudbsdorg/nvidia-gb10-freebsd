/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * extras_test.c - the calls of the runtime that a program such as ggml makes
 * beside the streams: the attribute of a device, the flags of a thread's
 * device, the memory of the device, the copy of a two-dimensional region,
 * the copy between two devices and the peer access.  The sources of libcuda
 * and of libcudart are compiled into this one program
 * (CUDA_NATIVE_TESTING), so the test holds and releases the timeline of the
 * fake backend to show that an async copy waits for its stream.
 *
 * Usage: extras_test device | copy2d | peer | pointer | host-alloc
 * Each negative case names the error path it drives.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "stream_waiter.h"

/* The bytes of the copy between two devices: more than one chunk of the
 * runtime. */
#define PEER_BYTES (((size_t)5 << 19))

/* The attribute of a device, the flags of a thread's device and the
 * memory of the device. */
static int
device_mode(int argc, char **argv)
{
	struct cudaDeviceProp properties;
	unsigned int flags = 99;
	size_t free_bytes = 0, total = 0, after = 0;
	int value = -1;
	void *memory = NULL;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaGetDeviceProperties(&properties, 0), cudaSuccess);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMultiProcessorCount, 0),
	    cudaSuccess);
	CHECK_EQ(value, properties.multiProcessorCount);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrComputeCapabilityMajor, 0),
	    cudaSuccess);
	CHECK_EQ(value, properties.major);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrComputeCapabilityMinor, 1),
	    cudaSuccess);
	CHECK_EQ(value, 1);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrWarpSize, 0), cudaSuccess);
	CHECK_EQ(value, properties.warpSize);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrPciDeviceId, 0),
	    cudaSuccess);
	CHECK_EQ(value, properties.pciDeviceID);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxThreadsPerBlock, 0),
	    cudaSuccess);
	CHECK_EQ(value, properties.maxThreadsPerBlock);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxSharedMemoryPerBlock,
	    0), cudaSuccess);
	CHECK_EQ(value, properties.sharedMemPerBlock);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrCooperativeLaunch, 0),
	    cudaSuccess);
	CHECK_EQ(value, 0);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrIntegrated, 1), cudaSuccess);
	CHECK_EQ(value, 1);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxSharedMemoryPerBlockOptin, 0),
	    cudaSuccess);
	CHECK(value > 0);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxBlockDimZ, 0), cudaSuccess);
	CHECK_EQ(value, 64);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxGridDimX, 0), cudaSuccess);
	CHECK_EQ(value, 0x7fffffff);
	CHECK_EQ(cudaDeviceGetAttribute(&value, cudaDevAttrMaxGridDimY, 0), cudaSuccess);
	CHECK_EQ(value, 65535);
	/* The refusals: a pointer, a device, an attribute of no number, an
	 * attribute of the reference the runtime does not report, and an
	 * attribute the driver does not answer. */
	FAILS(cudaDeviceGetAttribute(NULL, cudaDevAttrWarpSize, 0), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetAttribute(&value, cudaDevAttrWarpSize, -1), cudaErrorInvalidDevice);
	FAILS(cudaDeviceGetAttribute(&value, cudaDevAttrWarpSize, 2), cudaErrorInvalidDevice);
	FAILS(cudaDeviceGetAttribute(&value, (enum cudaDeviceAttr)0, 0), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetAttribute(&value, (enum cudaDeviceAttr)-3, 0), cudaErrorInvalidValue);
	FAILS_REASON(cudaDeviceGetAttribute(&value, (enum cudaDeviceAttr)38, 0), cudaErrorNotSupported, "attribute 38");
	setenv("CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE", "1", 1);
	FAILS(cudaDeviceGetAttribute(&value, cudaDevAttrCooperativeLaunch, 0), cudaErrorNotSupported);
	unsetenv("CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE");

	/* The flags of the thread's device: recorded per device. */
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaGetDeviceFlags(&flags), cudaSuccess);
	CHECK_EQ(flags, cudaDeviceScheduleAuto);
	CHECK_EQ(cudaSetDeviceFlags(cudaDeviceScheduleBlockingSync | cudaDeviceMapHost),
	    cudaSuccess);
	CHECK_EQ(cudaGetDeviceFlags(&flags), cudaSuccess);
	CHECK_EQ(flags, cudaDeviceScheduleBlockingSync | cudaDeviceMapHost);
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	CHECK_EQ(cudaGetDeviceFlags(&flags), cudaSuccess);
	CHECK_EQ(flags, cudaDeviceScheduleAuto);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	FAILS(cudaGetDeviceFlags(NULL), cudaErrorInvalidValue);
	FAILS(cudaSetDeviceFlags(0x100), cudaErrorInvalidValue);
	FAILS_REASON(cudaSetDeviceFlags(cudaDeviceScheduleSpin | cudaDeviceScheduleYield), cudaErrorInvalidValue, "more than one schedule");
	CHECK_EQ(cudaGetDeviceFlags(&flags), cudaSuccess);
	CHECK_EQ(flags, cudaDeviceScheduleBlockingSync | cudaDeviceMapHost);
	/* The reset of the device puts the flags back. */
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaGetDeviceFlags(&flags), cudaSuccess);
	CHECK_EQ(flags, cudaDeviceScheduleAuto);

	/* The memory of the device. */
	FAILS(cudaMemGetInfo(NULL, &total), cudaErrorInvalidValue);
	FAILS(cudaMemGetInfo(&free_bytes, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemGetInfo(&free_bytes, &total), cudaSuccess);
	CHECK_EQ(total, properties.totalGlobalMem);
	CHECK(free_bytes <= total);
	CHECK_EQ(cudaMalloc(&memory, 1 << 20), cudaSuccess);
	CHECK_EQ(cudaMemGetInfo(&after, &total), cudaSuccess);
	CHECK_EQ(free_bytes - after, 1 << 20);
	/* Two allocations never share an address: the second is a whole size
	 * past the first, whichever way the addresses run. */
	{
		void *second = NULL;
		uintptr_t low, high;

		CHECK_EQ(cudaMalloc(&second, 1 << 20), cudaSuccess);
		low = (uintptr_t)memory < (uintptr_t)second ? (uintptr_t)memory :
		    (uintptr_t)second;
		high = (uintptr_t)memory < (uintptr_t)second ? (uintptr_t)second :
		    (uintptr_t)memory;
		CHECK(high - low >= (1 << 20));
		CHECK_EQ(cudaFree(second), cudaSuccess);
	}
	CHECK_EQ(cudaFree(memory), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("device"));
}

/* A region of rows a pitch apart, host to device and back. */
static int
copy2d_mode(int argc, char **argv)
{
	enum { PITCH = 16, WIDTH = 6, HEIGHT = 5, REGION = PITCH * HEIGHT };
	unsigned char host[REGION], back[REGION], twice[REGION];
	void *device = NULL, *other = NULL;
	cudaStream_t s = NULL;
	struct waiter w = { 0 };
	size_t row, col;

	(void)argc;
	(void)argv;
	for (row = 0; row < REGION; row++)
		host[row] = (unsigned char)(row + 1);
	CHECK_EQ(cudaMalloc(&device, REGION), cudaSuccess);
	CHECK_EQ(cudaMalloc(&other, REGION), cudaSuccess);
	CHECK_EQ(cudaMemset(device, 0, REGION), cudaSuccess);
	CHECK_EQ(cudaMemset(other, 0, REGION), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&s), cudaSuccess);
	/* The width of each row only, a pitch apart. */
	CHECK_EQ(cudaMemcpy2D(device, PITCH, host, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyHostToDevice), cudaSuccess);
	memset(back, 0xee, sizeof(back));
	CHECK_EQ(cudaMemcpy2D(back, PITCH, device, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyDeviceToHost), cudaSuccess);
	for (row = 0; row < HEIGHT; row++)
		for (col = 0; col < PITCH; col++)
			CHECK_EQ(back[row * PITCH + col], col < WIDTH ?
			    host[row * PITCH + col] : 0xee);
	/* Pitches that differ, a device to device copy, on a stream. */
	CHECK_EQ(cudaMemcpy2DAsync(other, PITCH, device, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyDeviceToDevice, s), cudaSuccess);
	memset(twice, 0xee, sizeof(twice));
	CHECK_EQ(cudaMemcpy2D(twice, WIDTH, other, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyDefault), cudaSuccess);
	for (row = 0; row < HEIGHT; row++)
		for (col = 0; col < WIDTH; col++)
			CHECK_EQ(twice[row * WIDTH + col], host[row * PITCH + col]);
	/* Rows that follow each other are one copy. */
	CHECK_EQ(cudaMemcpy2D(device, PITCH, host, PITCH, PITCH, HEIGHT,
	    cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, device, REGION, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK(memcmp(back, host, REGION) == 0);
	/* Nothing to copy: success, and the stream is still checked. */
	CHECK_EQ(cudaMemcpy2D(device, PITCH, host, PITCH, 0, HEIGHT,
	    cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaMemcpy2D(device, PITCH, host, PITCH, WIDTH, 0,
	    cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaMemcpy2DAsync(device, PITCH, host, PITCH, WIDTH, 0,
	    cudaMemcpyHostToDevice, NULL), cudaSuccess);
	CHECK_EQ(cudaMemcpy2DAsync(device, PITCH, host, PITCH, WIDTH, 0,
	    cudaMemcpyHostToDevice, s), cudaSuccess);
	FAILS(cudaMemcpy2DAsync(device, PITCH, host, PITCH, WIDTH, 0,
	    cudaMemcpyHostToDevice, BOGUS_HANDLE), cudaErrorInvalidResourceHandle);
	/* A kind that is not a kind is refused whatever the region. */
	FAILS(cudaMemcpy2D(device, PITCH, host, PITCH, 0, HEIGHT,
	    (cudaMemcpyKind)999), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2DAsync(device, PITCH, host, PITCH, WIDTH, 0,
	    (cudaMemcpyKind)-1, s), cudaErrorInvalidValue);
	/* The refusals. */
	FAILS(cudaMemcpy2D(NULL, PITCH, host, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2D(device, PITCH, NULL, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2D(device, WIDTH - 1, host, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyHostToDevice), cudaErrorInvalidPitchValue);
	FAILS_REASON(cudaMemcpy2D(device, PITCH, host, WIDTH - 1, WIDTH, HEIGHT, cudaMemcpyHostToDevice), cudaErrorInvalidPitchValue, "pitch");
	FAILS(cudaMemcpy2D(device, SIZE_MAX / 2, host, SIZE_MAX / 2, WIDTH,
	    HEIGHT, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2D(device, SIZE_MAX, host, SIZE_MAX, SIZE_MAX, 2,
	    cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2D(device, PITCH, host, PITCH, SIZE_MAX, 2,
	    cudaMemcpyHostToDevice), cudaErrorInvalidPitchValue);
	/* A kind that does not fit the pointers, and a region that leaves the
	 * allocation. */
	FAILS(cudaMemcpy2D(device, PITCH, host, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2D(device, PITCH, host, PITCH, WIDTH, HEIGHT + 1,
	    cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy2DAsync(device, PITCH, host, PITCH, WIDTH, HEIGHT,
	    cudaMemcpyHostToDevice, BOGUS_HANDLE), cudaErrorInvalidResourceHandle);
	/* A copy on a stream that waits for an event waits for it. */
	{
		cudaEvent_t e = NULL;

		CHECK_EQ(cudaEventCreate(&e), cudaSuccess);
		w.dst = device;
		w.src = host;
		blocked_until_release(&w, s, e, call_copy2d_async);
		CHECK_EQ(w.result, cudaSuccess);
		CHECK_EQ(cudaEventDestroy(e), cudaSuccess);
	}
	CHECK_EQ(cudaStreamDestroy(s), cudaSuccess);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cudaFree(other), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("copy2d"));
}

/* The peer calls: the answer for two devices that cannot address each
 * other, and the copy between devices through the host. */
static int
peer_mode(int argc, char **argv)
{
	unsigned char *host, *back;
	void *on0 = NULL, *on1 = NULL, *twin = NULL;
	cudaStream_t s = NULL;
	struct waiter w = { 0 };
	cudaEvent_t e = NULL;
	size_t i;
	int can = 7, device = -1;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaDeviceCanAccessPeer(&can, 0, 1), cudaSuccess);
	CHECK_EQ(can, 0);
	can = 7;
	CHECK_EQ(cudaDeviceCanAccessPeer(&can, 0, 0), cudaSuccess);
	CHECK_EQ(can, 0);
	FAILS(cudaDeviceCanAccessPeer(NULL, 0, 1), cudaErrorInvalidValue);
	FAILS(cudaDeviceCanAccessPeer(&can, 0, 2), cudaErrorInvalidDevice);
	FAILS(cudaDeviceCanAccessPeer(&can, -1, 1), cudaErrorInvalidDevice);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	FAILS_REASON(cudaDeviceEnablePeerAccess(1, 0),
	    cudaErrorPeerAccessUnsupported, "cudaMemcpyPeer");
	FAILS(cudaDeviceEnablePeerAccess(1, 1), cudaErrorInvalidValue);
	FAILS(cudaDeviceEnablePeerAccess(0, 0), cudaErrorInvalidDevice);
	FAILS(cudaDeviceEnablePeerAccess(2, 0), cudaErrorInvalidDevice);
	FAILS_REASON(cudaDeviceDisablePeerAccess(1),
	    cudaErrorPeerAccessNotEnabled, "cudaMemcpyPeer");
	FAILS(cudaDeviceDisablePeerAccess(0), cudaErrorInvalidDevice);
	FAILS(cudaDeviceDisablePeerAccess(-1), cudaErrorInvalidDevice);

	host = malloc(PEER_BYTES);
	back = malloc(PEER_BYTES);
	CHECK(host != NULL && back != NULL);
	if (host == NULL || back == NULL)
		return (t_done("peer"));
	for (i = 0; i < PEER_BYTES; i++)
		host[i] = (unsigned char)(i * 7 + 3);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaMalloc(&on0, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaMemcpy(on0, host, PEER_BYTES, cudaMemcpyHostToDevice),
	    cudaSuccess);
	CHECK_EQ(cudaMalloc(&twin, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	CHECK_EQ(cudaMalloc(&on1, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&s), cudaSuccess);
	/* Device 0 to device 1, more bytes than one chunk, the calling
	 * thread's device is what it was. */
	CHECK_EQ(cudaMemcpyPeer(on1, 1, on0, 0, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 1);
	CHECK_EQ(cudaMemcpy(back, on1, PEER_BYTES, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK(memcmp(back, host, PEER_BYTES) == 0);
	/* And back, on a stream of the thread's device. */
	CHECK_EQ(cudaMemset(on1, 0, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaMemcpyPeerAsync(on1, 1, on0, 0, 100, s), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, on1, 100, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, host, 100) == 0);
	CHECK_EQ(cudaMemcpyPeer(twin, 0, on1, 1, 100), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 1);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, twin, 100, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, host, 100) == 0);
	/* The same device on both sides. */
	CHECK_EQ(cudaMemcpyPeer(twin, 0, on0, 0, PEER_BYTES), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, twin, PEER_BYTES, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK(memcmp(back, host, PEER_BYTES) == 0);
	CHECK_EQ(cudaMemcpyPeer(on1, 1, on0, 0, 0), cudaSuccess);
	/* The refusals. */
	/* A range that leaves the allocation that holds its start is refused
	 * before any chunk is copied, so it cannot land in the next one. */
	FAILS(cudaMemcpyPeer(on1, 1, on0, 0, PEER_BYTES + 1), cudaErrorInvalidValue);
	FAILS(cudaMemcpyPeer(on1, 1, (char *)on0 + 1, 0, PEER_BYTES),
	    cudaErrorInvalidValue);
	FAILS(cudaMemcpyPeer(NULL, 1, on0, 0, 8), cudaErrorInvalidValue);
	FAILS(cudaMemcpyPeer(on1, 1, NULL, 0, 8), cudaErrorInvalidValue);
	FAILS(cudaMemcpyPeer(on1, 2, on0, 0, 8), cudaErrorInvalidDevice);
	FAILS(cudaMemcpyPeer(on1, 1, on0, -1, 8), cudaErrorInvalidDevice);
	FAILS(cudaMemcpyPeerAsync(on1, 1, on0, 0, 8, BOGUS_HANDLE),
	    cudaErrorInvalidResourceHandle);
	/* An address of the wrong device: the driver refuses the read, and
	 * the thread's device is still the one it was. */
	FAILS(cudaMemcpyPeer(on0, 0, on1, 0, 8), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 0);
	/* The copy on a stream waits for the stream. */
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(s), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&e), cudaSuccess);
	w.dst = on1;
	w.src = on1;
	blocked_until_release(&w, s, e, call_peer_async);
	CHECK_EQ(w.result, cudaSuccess);
	CHECK_EQ(cudaEventDestroy(e), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(s), cudaSuccess);
	CHECK_EQ(cudaFree(on1), cudaSuccess);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaFree(on0), cudaSuccess);
	CHECK_EQ(cudaFree(twin), cudaSuccess);
	free(host);
	free(back);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("peer"));
}

enum pointer_test_device {
	POINTER_OWNER_DEVICE,
	POINTER_OTHER_DEVICE,
};

/* Check interior aliases, including the byte offset reported for pinned
 * host memory. */
enum { POINTER_INTERIOR_OFFSET = 8 };

#include "pointer_vmm.h"

struct pointer_query {
	const void *pointer;
	struct cudaPointerAttributes attributes;
	cudaError_t result;
	CUresult current_result;
	CUcontext current;
};

static void *
query_pointer_on_fresh_thread(void *argument)
{
	struct pointer_query *query = argument;

	query->result = cudaPointerGetAttributes(&query->attributes,
	    query->pointer);
	query->current_result = cuCtxGetCurrent(&query->current);
	return (NULL);
}

static void
check_other_device_aliases(void *device, void *pinned)
{
	const void *device_interior = (const char *)device + POINTER_INTERIOR_OFFSET;
	const void *host_interior = (const char *)pinned + POINTER_INTERIOR_OFFSET;
	struct cudaPointerAttributes attributes;
	struct pointer_query fresh = { 0 };
	pthread_t worker;
	void *other = NULL;
	int result, selected;

	CHECK_EQ(cudaSetDevice(POINTER_OTHER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, device_interior), cudaSuccess);
	CHECK_EQ(attributes.type, cudaMemoryTypeDevice);
	CHECK_EQ(attributes.device, POINTER_OWNER_DEVICE);
	CHECK(attributes.devicePointer == NULL && attributes.hostPointer == NULL);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, host_interior), cudaSuccess);
	CHECK_EQ(attributes.type, cudaMemoryTypeHost);
	CHECK_EQ(attributes.device, POINTER_OWNER_DEVICE);
	CHECK(attributes.devicePointer == NULL && attributes.hostPointer == host_interior);
	CHECK_EQ(cudaGetDevice(&selected), cudaSuccess);
	CHECK_EQ(selected, POINTER_OTHER_DEVICE);

	if (cudaMalloc(&other, POINTER_INTERIOR_OFFSET) == cudaSuccess) {
		fresh.pointer = other;
		result = pthread_create(&worker, NULL, query_pointer_on_fresh_thread,
		    &fresh);
		CHECK_EQ(result, 0);
		if (result == 0) {
			CHECK_EQ(pthread_join(worker, NULL), 0);
			CHECK_EQ(fresh.result, cudaSuccess);
			CHECK_EQ(fresh.attributes.type, cudaMemoryTypeDevice);
			CHECK_EQ(fresh.attributes.device, POINTER_OTHER_DEVICE);
			CHECK(fresh.attributes.devicePointer == NULL);
			CHECK_EQ(fresh.current_result, CUDA_SUCCESS);
			CHECK(fresh.current == NULL);
		}
		CHECK_EQ(cudaFree(other), cudaSuccess);
	}
	CHECK(other != NULL);
	CHECK_EQ(cudaSetDevice(POINTER_OWNER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, device_interior), cudaSuccess);
	CHECK(attributes.devicePointer == device_interior);
}

/* What the runtime tells of a pointer, and the registration of host memory
 * a program already holds. */
static int
host_alloc_mode(int argc, char **argv)
{
	unsigned char sample = 0;
	void *pinned = &sample;
	struct cudaPointerAttributes attributes;

	(void)argc;
	(void)argv;
	FAILS(cudaHostAlloc(NULL, sizeof(sample), cudaHostAllocDefault),
	    cudaErrorInvalidValue);
	FAILS(cudaHostAlloc(&pinned, sizeof(sample), UNKNOWN_FLAG),
	    cudaErrorInvalidValue);
	FAILS(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocPortable),
	    cudaErrorNotSupported);
	FAILS(cudaHostAlloc(&pinned, sizeof(sample),
	    cudaHostAllocMapped | cudaHostAllocWriteCombined),
	    cudaErrorNotSupported);
	FAILS(cudaHostAlloc(&pinned, SIZE_MAX, cudaHostAllocDefault),
	    cudaErrorMemoryAllocation);
	CHECK_EQ(pinned, &sample);
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocDefault),
	    cudaSuccess);
	CHECK(pinned != &sample && pinned != NULL);
	if (pinned != &sample && pinned != NULL)
		CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = NULL;
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocMapped),
	    cudaSuccess);
	CHECK(pinned != NULL);
	if (pinned != NULL) {
		*(unsigned char *)pinned = sample;
		CHECK_EQ(cudaPointerGetAttributes(&attributes, pinned), cudaSuccess);
		CHECK_EQ(attributes.type, cudaMemoryTypeHost);
		CHECK_EQ(attributes.hostPointer, pinned);
		CHECK(attributes.devicePointer != NULL);
		CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	}
	pinned = &sample;
	CHECK_EQ(cudaHostAlloc(&pinned, 0, cudaHostAllocDefault), cudaSuccess);
	CHECK_EQ(pinned, NULL);
	return (t_done("host-alloc"));
}

static int
pointer_mode(int argc, char **argv)
{
	struct cudaPointerAttributes a;
	static char own[4096];
	void *device = NULL, *pinned = NULL;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaPointerGetAttributes(NULL, own), cudaErrorInvalidValue);
	/* Memory the library does not know is the program's own. */
	CHECK_EQ(cudaPointerGetAttributes(&a, own), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeUnregistered);
	CHECK_EQ(a.device, cudaInvalidDeviceId);
	CHECK(a.devicePointer == NULL && a.hostPointer == own);
	CHECK_EQ(cudaPointerGetAttributes(&a, NULL), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeUnregistered);
	CHECK_EQ(cudaMalloc(&device, sizeof(own)), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&a, (char *)device + 8), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeDevice);
	CHECK_EQ(a.device, 0);
	CHECK(a.devicePointer == (char *)device + 8);
	CHECK(a.hostPointer == NULL);
	CHECK_EQ(cudaMallocHost(&pinned, sizeof(own)), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&a, (char *)pinned + 8), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeHost);
	CHECK(a.hostPointer == (char *)pinned + 8);
	CHECK(a.devicePointer != NULL);
	if (device != NULL && pinned != NULL)
		check_other_device_aliases(device, pinned);
	check_vmm_alias();
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&a, (char *)device + 8), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeUnregistered);
	/* Registered memory is host memory with no device address, and it is
	 * copied from like any other. */
	CHECK_EQ(cudaHostRegister(own, sizeof(own), cudaHostRegisterPortable),
	    cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&a, own + 16), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeHost);
	CHECK(a.hostPointer == own + 16);
	CHECK(a.devicePointer == NULL);
	CHECK_EQ(cudaHostRegister(own + 8, 8, 0),
	    cudaErrorHostMemoryAlreadyRegistered);
	CHECK_EQ(cudaHostRegister(own, sizeof(own), cudaHostRegisterMapped),
	    cudaErrorNotSupported);
	CHECK_EQ(cudaHostUnregister(own + 8), cudaErrorHostMemoryNotRegistered);
	CHECK_EQ(cudaHostUnregister(own), cudaSuccess);
	CHECK_EQ(cudaHostUnregister(own), cudaErrorHostMemoryNotRegistered);
	CHECK_EQ(cudaPointerGetAttributes(&a, own), cudaSuccess);
	CHECK_EQ(a.type, cudaMemoryTypeUnregistered);
	return (t_done("pointer"));
}

int
main(int argc, char **argv)
{
	static const struct test_mode modes[] = {
		{ "device", device_mode }, { "copy2d", copy2d_mode },
		{ "peer", peer_mode }, { "pointer", pointer_mode },
		{ "host-alloc", host_alloc_mode }
	};

	return (modes_main(argc, argv, modes, sizeof(modes) / sizeof(modes[0]),
	    "extras_test device|copy2d|peer|pointer|host-alloc"));
}
