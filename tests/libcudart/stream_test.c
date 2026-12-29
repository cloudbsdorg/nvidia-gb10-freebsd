/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_test.c - the streams and the events of the runtime, and the calls
 * of the runtime that a program such as ggml makes beside them.  The sources
 * of libcuda and of libcudart are compiled into this one program
 * (CUDA_NATIVE_TESTING), so the test holds and releases the timeline of the
 * fake backend and sets its clock: nothing depends on how fast the machine
 * is.  A wait that must block is checked with a flag the waiter sets once it
 * is through, read before the release and after it.
 *
 * Usage: stream_test streams | ordering
 * Each negative case names the error path it drives.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cuda_runtime_api.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "stream_waiter.h"

#define FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"
#define FATBIN_WRAPPER_MAGIC 0x466243b1

/* The clock of the fake timeline, in nanoseconds, and the time it moves
 * between two records. */
#define CLOCK_START_NS 1000000000ULL
#define STEP_NS 3500000ULL

struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

static const char noargs_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n";

/* Check creation without touching a handle if the call under test failed. */
static void
check_created_stream(cudaError_t result, cudaStream_t stream,
    unsigned int flags, int priority)
{
	CHECK_EQ(result, cudaSuccess);
	CHECK(stream != NULL);
	if (result != cudaSuccess || stream == NULL)
		return;
	CHECK_EQ(stream->base.flags, flags);
	CHECK_EQ(stream->priority, priority);
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
}

static void
stream_creation(void)
{
	/* Outside both ends of the range, so an omitted output write is visible. */
	const int unset_priority = CU_STREAM_PRIORITY_LEAST + 1;
	int least = unset_priority, greatest = unset_priority;
	cudaStream_t stream = NULL;
	cudaError_t result;

	CHECK_EQ(cudaDeviceGetStreamPriorityRange(&least, &greatest), cudaSuccess);
	CHECK_EQ(least, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(greatest, CU_STREAM_PRIORITY_GREATEST);
	CHECK_EQ(cudaDeviceGetStreamPriorityRange(NULL, NULL), cudaSuccess);
	least = unset_priority;
	CHECK_EQ(cudaDeviceGetStreamPriorityRange(&least, NULL), cudaSuccess);
	CHECK_EQ(least, CU_STREAM_PRIORITY_LEAST);
	greatest = unset_priority;
	CHECK_EQ(cudaDeviceGetStreamPriorityRange(NULL, &greatest), cudaSuccess);
	CHECK_EQ(greatest, CU_STREAM_PRIORITY_GREATEST);

	FAILS(cudaStreamCreateWithPriority(&stream, UNKNOWN_FLAG, least),
	    cudaErrorInvalidValue);
	FAILS(cudaStreamCreateWithPriority(NULL, cudaStreamDefault, least),
	    cudaErrorInvalidValue);
	result = cudaStreamCreateWithPriority(&stream, cudaStreamNonBlocking,
	    greatest);
	check_created_stream(result, stream, cudaStreamNonBlocking, greatest);
	stream = NULL;
	result = cudaStreamCreateWithPriority(&stream, cudaStreamDefault, least + 1);
	check_created_stream(result, stream, cudaStreamDefault, least);
	stream = NULL;
	result = cudaStreamCreateWithPriority(&stream, cudaStreamDefault,
	    greatest - 1);
	check_created_stream(result, stream, cudaStreamDefault, greatest);
	(void)cudaGetLastError();

	FAILS(cudaStreamCreateWithFlags(NULL, cudaStreamDefault),
	    cudaErrorInvalidValue);
	stream = NULL;
	FAILS(cudaStreamCreateWithFlags(&stream, UNKNOWN_FLAG), cudaErrorInvalidValue);
	result = cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking);
	check_created_stream(result, stream, cudaStreamNonBlocking, least);

	FAILS(cudaStreamCreate(NULL), cudaErrorInvalidValue);
	stream = NULL;
	result = cudaStreamCreate(&stream);
	check_created_stream(result, stream, cudaStreamDefault, least);
}

static CUresult
no_stream_memory(void *context, int priority, void **stream)
{
	(void)context;
	(void)priority;
	(void)stream;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

/* Use the native stream operations with a model context. Creation and
 * destruction only manage host handles, so this needs no hardware queue. */
static void
native_stream_priority(void)
{
	struct CUctx_st *context = cuda_current_context();
	const cuda_provider *saved;
	cuda_provider provider;
	cuda_sync_ops sync;
	cudaStream_t stream = NULL;
	cudaError_t result;
	int least = CU_STREAM_PRIORITY_LEAST + 1;
	int greatest = CU_STREAM_PRIORITY_LEAST + 1;

	CHECK(context != NULL);
	if (context == NULL)
		return;
	saved = context->device->provider;
	provider = *saved;
	provider.sync = &cuda_nvrm_sync_ops;
	context->device->provider = &provider;

	/* NVRM submits all streams to one queue with its default priority. */
	CHECK_EQ(cudaDeviceGetStreamPriorityRange(&least, &greatest), cudaSuccess);
	CHECK_EQ(least, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(greatest, CU_STREAM_PRIORITY_LEAST);
	result = cudaStreamCreateWithPriority(&stream, cudaStreamNonBlocking,
	    CU_STREAM_PRIORITY_GREATEST);
	check_created_stream(result, stream, cudaStreamNonBlocking,
	    CU_STREAM_PRIORITY_LEAST);
	(void)cudaGetLastError();
	sync = cuda_nvrm_sync_ops;
	sync.stream_create = no_stream_memory;
	provider.sync = &sync;
	stream = NULL;
	FAILS(cudaStreamCreate(&stream), cudaErrorMemoryAllocation);
	FAILS(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking),
	    cudaErrorMemoryAllocation);
	FAILS(cudaStreamCreateWithPriority(&stream, cudaStreamDefault, least),
	    cudaErrorMemoryAllocation);
	CHECK_EQ(stream, NULL);

	provider.sync = NULL;
	FAILS(cudaDeviceGetStreamPriorityRange(&least, &greatest),
	    cudaErrorNotSupported);
	context->device->provider = saved;
}

/* The creation, the wrong handles and the flags of the streams and the
 * events. */
static int
streams_mode(int argc, char **argv)
{
	cudaStream_t s = NULL, dead = NULL;
	cudaEvent_t a = NULL, b = NULL, plain = NULL, gone = NULL;
	unsigned live = cuda_fake_sync_live();

	(void)argc;
	(void)argv;
	stream_creation();
	native_stream_priority();
	CHECK_EQ(cudaStreamCreate(&s), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&dead), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(dead), cudaSuccess);
	FAILS(cudaStreamDestroy(dead), cudaErrorInvalidResourceHandle);
	FAILS(cudaStreamSynchronize(dead), cudaErrorInvalidResourceHandle);
	FAILS(cudaStreamQuery(BOGUS_HANDLE), cudaErrorInvalidResourceHandle);
	FAILS_REASON(cudaStreamDestroy(NULL), cudaErrorInvalidResourceHandle, "default stream");
	FAILS_REASON(cudaStreamDestroy(cudaStreamLegacy),
	    cudaErrorInvalidResourceHandle, "default stream");
	FAILS(cudaStreamWaitEvent(dead, NULL, 0), cudaErrorInvalidResourceHandle);

	CHECK_EQ(cudaEventCreate(&a), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&b), cudaSuccess);
	CHECK_EQ(cudaEventCreateWithFlags(&plain, cudaEventDisableTiming |
	    cudaEventBlockingSync), cudaSuccess);
	FAILS(cudaEventCreateWithFlags(&gone, UNKNOWN_FLAG),
	    cudaErrorInvalidValue);
	FAILS(cudaEventCreateWithFlags(NULL, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaEventCreate(&gone), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(gone), cudaSuccess);
	FAILS(cudaEventDestroy(gone), cudaErrorInvalidResourceHandle);
	FAILS(cudaEventRecord(gone, s), cudaErrorInvalidResourceHandle);
	FAILS(cudaEventRecord(gone, cudaStreamLegacy),
	    cudaErrorInvalidResourceHandle);
	FAILS(cudaEventRecord(NULL, cudaStreamLegacy),
	    cudaErrorInvalidResourceHandle);
	FAILS(cudaEventRecord(a, dead), cudaErrorInvalidResourceHandle);
	FAILS(cudaEventSynchronize(gone), cudaErrorInvalidResourceHandle);
	FAILS(cudaEventQuery(gone), cudaErrorInvalidResourceHandle);
	FAILS(cudaStreamWaitEvent(s, gone, 0), cudaErrorInvalidResourceHandle);
	FAILS_REASON(cudaStreamWaitEvent(s, a, 1), cudaErrorInvalidValue,
	    "cudaEventWaitDefault");

	/* The time between two events, on a clock the test sets. */
	{
		float ms = 0;

		cuda_fake_sync_clock_manual(1, CLOCK_START_NS);
		CHECK_EQ(cudaEventRecord(a, s), cudaSuccess);
		cuda_fake_sync_clock_manual(1, CLOCK_START_NS + STEP_NS);
		CHECK_EQ(cudaEventRecord(b, s), cudaSuccess);
		CHECK_EQ(cudaEventRecord(plain, s), cudaSuccess);
		CHECK_EQ(cudaEventElapsedTime(&ms, a, b), cudaSuccess);
		CHECK(ms > 3.49f && ms < 3.51f);
		CHECK_EQ(cudaEventElapsedTime(&ms, b, a), cudaSuccess);
		CHECK(ms < -3.49f && ms > -3.51f);
		FAILS(cudaEventElapsedTime(NULL, a, b), cudaErrorInvalidValue);
		FAILS(cudaEventElapsedTime(&ms, a, plain),
		    cudaErrorInvalidResourceHandle);
		FAILS(cudaEventElapsedTime(&ms, a, gone),
		    cudaErrorInvalidResourceHandle);
		cuda_fake_sync_clock_manual(0, 0);
	}
	{
		cudaEvent_t never = NULL;
		float ms = 0;

		CHECK_EQ(cudaEventCreate(&never), cudaSuccess);
		FAILS_REASON(cudaEventElapsedTime(&ms, a, never), cudaErrorInvalidResourceHandle, "never recorded");
		CHECK_EQ(cudaEventDestroy(never), cudaSuccess);
	}
	/* An event of the stream's device only: another device's context
	 * refuses the handle. */
	CHECK_EQ(cudaStreamDestroy(s), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(a), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(b), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(plain), cudaSuccess);
	CHECK_EQ(cuda_fake_sync_live(), live);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("streams"));
}

/* Registers the one kernel of the module that the launch needs. */
static void **
register_noargs(void)
{
	/* Maximum threads per block for the registered SM 120 kernel. */
	enum { thread_limit = 1024 };
	static char fatbin_data[1024];
	static struct fatbin_wrapper wrapper;
	void **handle;
	int length;

	length = snprintf(fatbin_data, sizeof(fatbin_data), FATBIN_MAGIC
	    "member kind=ptx sm=120 size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", strlen(noargs_ptx));
	memcpy(fatbin_data + length, noargs_ptx, strlen(noargs_ptx) + 1);
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = fatbin_data;
	wrapper.unused = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	if (handle != NULL)
		CHECK_EQ(__cudaRegisterFunction(handle,
		    NOARGS_STUB, "noargs", "noargs", thread_limit, NULL,
		    NULL, NULL, NULL, NULL), 0);
	return (handle);
}

/* An event that is not reached is not ready, and not being ready is an
 * answer: it is not the error of the thread.  A wait for it blocks until it
 * is reached. */
static void
check_not_ready(void)
{
	cudaStream_t s = NULL;
	cudaEvent_t e = NULL, f = NULL, explicit_legacy = NULL;
	struct waiter ev = { 0 }, st = { 0 }, legacy = { 0 }, dev = { 0 };
	float ms = 0;

	CHECK_EQ(cudaStreamCreate(&s), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&e), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&f), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&explicit_legacy), cudaSuccess);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(e, s), cudaSuccess);
	CHECK_EQ(cudaEventQuery(e), cudaErrorNotReady);
	CHECK_EQ(cudaStreamQuery(s), cudaErrorNotReady);
	CHECK_EQ(cudaStreamQuery(NULL), cudaErrorNotReady);
	CHECK_EQ(cudaStreamQuery(cudaStreamLegacy), cudaErrorNotReady);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaStreamWaitEvent(cudaStreamLegacy, e, cudaEventWaitDefault),
	    cudaSuccess);
	/* Later records are held by the stream dependency. */
	cuda_fake_sync_hold(0);
	CHECK_EQ(cudaEventRecord(f, NULL), cudaSuccess);
	CHECK_EQ(cudaEventRecord(explicit_legacy, cudaStreamLegacy), cudaSuccess);
	CHECK_EQ(cudaEventQuery(f), cudaErrorNotReady);
	CHECK_EQ(cudaEventQuery(explicit_legacy), cudaErrorNotReady);
	CHECK_EQ(cudaEventElapsedTime(&ms, e, f), cudaErrorNotReady);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	ev.event = e;
	st.stream = s;
	legacy.stream = cudaStreamLegacy;
	waiter_start(&ev, call_event_sync);
	waiter_start(&st, call_stream_sync);
	waiter_start(&legacy, call_stream_sync);
	waiter_start(&dev, call_device_sync);
	settle();
	CHECK_EQ(waiter_through(&ev), 0);
	CHECK_EQ(waiter_through(&st), 0);
	CHECK_EQ(waiter_through(&legacy), 0);
	CHECK_EQ(waiter_through(&dev), 0);
	cuda_fake_sync_release();
	waiter_join(&ev);
	waiter_join(&st);
	waiter_join(&legacy);
	waiter_join(&dev);
	CHECK_EQ(ev.result, cudaSuccess);
	CHECK_EQ(st.result, cudaSuccess);
	CHECK_EQ(legacy.result, cudaSuccess);
	CHECK_EQ(dev.result, cudaSuccess);
	CHECK_EQ(cudaEventQuery(e), cudaSuccess);
	CHECK_EQ(cudaStreamQuery(s), cudaSuccess);
	CHECK_EQ(cudaStreamQuery(cudaStreamLegacy), cudaSuccess);
	CHECK_EQ(cudaEventElapsedTime(&ms, e, f), cudaSuccess);
	CHECK_EQ(cudaEventQuery(f), cudaSuccess);
	CHECK_EQ(cudaEventQuery(explicit_legacy), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(explicit_legacy), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(e), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(f), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(s), cudaSuccess);
}

/* Programmatic serialization must respect the same stream dependency. */
static void
check_launch_order(cudaStream_t a, cudaStream_t b, cudaEvent_t first,
    cudaError_t (*launch)(struct waiter *))
{
	struct waiter w = { .stream = b };
	unsigned before = cuda_fake_launch_count();
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(first, a), cudaSuccess);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cudaStreamWaitEvent(b, first, 0), cudaSuccess);
	waiter_start(&w, launch);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	CHECK_EQ(cuda_fake_launch_count(), before);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, cudaSuccess);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	/* A launch on a stream that is none is refused and runs nothing. */
	w.stream = BOGUS_HANDLE;
	FAILS(launch(&w), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
}

/* The work queued on a stream after a wait for an event is behind it: the
 * launch, the copy and the fill wait for it too. */
static void
check_order(void)
{
	cudaStream_t a = NULL, b = NULL;
	cudaEvent_t first = NULL, behind = NULL;
	struct waiter w = { 0 };
	unsigned char host[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	unsigned char back[8] = { 0 };
	void *device = NULL;
	void **handle;

	CHECK_EQ(cudaStreamCreate(&a), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&b), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&first), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&behind), cudaSuccess);
	CHECK_EQ(cudaMalloc(&device, 64), cudaSuccess);
	handle = register_noargs();
	CHECK(handle != NULL);
	/* b waits for an event of a that is not reached. */
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(first, a), cudaSuccess);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cudaStreamWaitEvent(b, first, cudaEventWaitDefault),
	    cudaSuccess);
	CHECK_EQ(cudaEventRecord(behind, b), cudaSuccess);
	CHECK_EQ(cudaEventQuery(behind), cudaErrorNotReady);

	w.stream = b;
	w.dst = device;
	w.src = host;
	waiter_start(&w, call_copy_async);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, device, 8, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK(memcmp(back, host, 8) == 0);

	/* The same for the fill and for the launch. */
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(first, a), cudaSuccess);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cudaStreamWaitEvent(b, first, 0), cudaSuccess);
	waiter_start(&w, call_set_async);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, cudaSuccess);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, device, 8, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	CHECK_EQ(back[0], 0x5a);
	CHECK_EQ(back[7], 0x5a);

	check_launch_order(a, b, first, call_launch);
	check_launch_order(a, b, first, call_dependent_launch);
	/* A copy and a fill on a stream that is none are refused. */
	w.stream = BOGUS_HANDLE;
	FAILS(call_copy_async(&w), cudaErrorInvalidResourceHandle);
	FAILS(call_set_async(&w), cudaErrorInvalidResourceHandle);

	__cudaUnregisterFatBinary(handle);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(first), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(behind), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(a), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(b), cudaSuccess);
}

/* A stream and an event belong to the device that made them. */
static void
check_other_device(void)
{
	cudaStream_t s = NULL;
	cudaEvent_t e = NULL;

	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaStreamCreate(&s), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&e), cudaSuccess);
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	FAILS_REASON(cudaStreamSynchronize(s), cudaErrorInvalidResourceHandle, "another context");
	FAILS(cudaStreamDestroy(s), cudaErrorInvalidResourceHandle);
	FAILS(cudaEventRecord(e, NULL), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventQuery(e), cudaSuccess);
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	CHECK_EQ(cudaStreamSynchronize(s), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(e), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(s), cudaSuccess);
}

static int
ordering_mode(int argc, char **argv)
{
	unsigned live = cuda_fake_sync_live();

	(void)argc;
	(void)argv;
	check_not_ready();
	check_order();
	check_other_device();
	CHECK_EQ(cuda_fake_sync_live(), live);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("ordering"));
}

int
main(int argc, char **argv)
{
	static const struct test_mode modes[] = {
		{ "streams", streams_mode }, { "ordering", ordering_mode }
	};

	return (modes_main(argc, argv, modes, sizeof(modes) / sizeof(modes[0]),
	    "stream_test streams|ordering"));
}
