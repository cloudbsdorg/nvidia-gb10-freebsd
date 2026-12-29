/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_waiter.h - what the stream tests of the runtime share: the macros
 * that name an error path, a thread that runs one call of the runtime and
 * says when it is through (for the calls that must block until the timeline
 * of the fake backend is released), and the calls it runs.
 */
#ifndef LIBCUDART_TEST_STREAM_WAITER_H_
#define LIBCUDART_TEST_STREAM_WAITER_H_

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <cuda_runtime_api.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "../libcuda/t.h"

/* The time a test gives a waiter to show it is not blocked. */
#define SETTLE_NS 50000000L
/* A pointer the runtime never made, as a stream or an event. */
#define BOGUS_HANDLE ((void *)(uintptr_t)0x10)
/* A flag bit nothing knows. */
#define UNKNOWN_FLAG 0x80U

#define REASON_HAS(text) do {						\
	const char *reason_ = cudaNativeLastFailureReason();		\
	CHECK(reason_ != NULL);						\
	if (reason_ != NULL)						\
		CHECK(strstr(reason_, (text)) != NULL);		\
} while (0)

/* A call that fails: its code, and the same code as the last error of the
 * thread, which the read then clears. */
/* The same, and the reason names what the caller must know; the reason is
 * read before the last error is, which clears it. */
#define FAILS_REASON(call, code, text) do {				\
	CHECK_EQ((call), (code));					\
	REASON_HAS(text);						\
	CHECK_EQ(cudaGetLastError(), (code));				\
} while (0)

#define FAILS(call, code) do {						\
	CHECK_EQ((call), (code));					\
	CHECK_EQ(cudaGetLastError(), (code));				\
} while (0)

static inline void
settle(void)
{
	struct timespec wait = { 0, SETTLE_NS };

	(void)nanosleep(&wait, NULL);
}

static inline dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 value;

	value.x = x;
	value.y = y;
	value.z = z;
	return (value);
}

/* A thread that runs one call and says when it is through. */
struct waiter {
	cudaError_t (*call)(struct waiter *);
	cudaStream_t stream;
	cudaEvent_t event;
	void *dst;
	const void *src;
	cudaError_t result;
	int through;
	pthread_t thread;
};

static inline void *
waiter_main(void *argument)
{
	struct waiter *w = argument;

	w->result = w->call(w);
	__atomic_store_n(&w->through, 1, __ATOMIC_RELEASE);
	return (NULL);
}

static inline int
waiter_through(struct waiter *w)
{
	return (__atomic_load_n(&w->through, __ATOMIC_ACQUIRE));
}

static inline void
waiter_start(struct waiter *w, cudaError_t (*call)(struct waiter *))
{
	w->call = call;
	w->through = 0;
	CHECK_EQ(pthread_create(&w->thread, NULL, waiter_main, w), 0);
}

static inline void
waiter_join(struct waiter *w)
{
	CHECK_EQ(pthread_join(w->thread, NULL), 0);
}

static inline cudaError_t
call_event_sync(struct waiter *w)
{
	return (cudaEventSynchronize(w->event));
}

static inline cudaError_t
call_stream_sync(struct waiter *w)
{
	return (cudaStreamSynchronize(w->stream));
}

static inline cudaError_t
call_device_sync(struct waiter *w)
{
	(void)w;
	return (cudaDeviceSynchronize());
}

static inline cudaError_t
call_copy_async(struct waiter *w)
{
	return (cudaMemcpyAsync(w->dst, w->src, 8, cudaMemcpyHostToDevice,
	    w->stream));
}

static inline cudaError_t
call_set_async(struct waiter *w)
{
	return (cudaMemsetAsync(w->dst, 0x5a, 8, w->stream));
}

/* Host registration key shared by both launch paths. */
#define NOARGS_STUB ((void *)(uintptr_t)0x2000)

static inline cudaError_t
call_dependent_launch(struct waiter *w)
{
	cudaLaunchAttribute attribute = {
		.id = cudaLaunchAttributeProgrammaticStreamSerialization,
		.val.programmaticStreamSerializationAllowed = 1
	};
	cudaLaunchConfig_t config = {
		.gridDim = dim3_of(1, 1, 1),
		.blockDim = dim3_of(1, 1, 1),
		.stream = w->stream,
		.attrs = &attribute,
		.numAttrs = 1
	};

	return (cudaLaunchKernelExC(&config, NOARGS_STUB, NULL));
}

static inline cudaError_t
call_launch(struct waiter *w)
{
	return (cudaLaunchKernel(NOARGS_STUB, dim3_of(1, 1, 1),
	    dim3_of(1, 1, 1), NULL, 0, w->stream));
}

static inline cudaError_t
call_copy2d_async(struct waiter *w)
{
	return (cudaMemcpy2DAsync(w->dst, 16, w->src, 16, 8, 2,
	    cudaMemcpyHostToDevice, w->stream));
}

static inline cudaError_t
call_peer_async(struct waiter *w)
{
	cudaError_t status;

	/* The stream and the memory are the second device's. */
	status = cudaSetDevice(1);
	if (status != cudaSuccess)
		return (status);
	return (cudaMemcpyPeerAsync(w->dst, 1, w->src, 1, 8, w->stream));
}


/* A call that must wait for an event of its stream: the timeline holds the
 * event, the call is started in a thread and shown not to be through, the
 * timeline is released and the call finishes.  The result is in w->result. */
static inline void
blocked_until_release(struct waiter *w, cudaStream_t stream, cudaEvent_t event,
    cudaError_t (*call)(struct waiter *))
{
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(event, stream), cudaSuccess);
	cuda_fake_sync_hold(0);
	w->stream = stream;
	waiter_start(w, call);
	settle();
	CHECK_EQ(waiter_through(w), 0);
	cuda_fake_sync_release();
	waiter_join(w);
}

/* The modes of a test program: a name, the function that runs it and the
 * name the usage line lists. */
struct test_mode {
	const char *name;
	int (*run)(int argc, char **argv);
};

static inline int
modes_main(int argc, char **argv, const struct test_mode *modes,
    size_t count, const char *usage)
{
	size_t i;

	if (argc >= 2)
		for (i = 0; i < count; i++)
			if (strcmp(argv[1], modes[i].name) == 0)
				return (modes[i].run(argc, argv));
	fprintf(stderr, "usage: %s\n", usage);
	return (2);
}

#endif
