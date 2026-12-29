/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_alias_calls.h - what the two programs on the device alias of pinned
 * host memory (host_alias_copy_test.c, host_alias_mixed_test.c) share: the
 * copy calls of the runtime under one signature, the pattern fill, and the
 * round trip between a host buffer and the alias at an offset.  The program
 * defines BYTES, OFFSET and SPAN before it includes this file.
 */
#ifndef HOST_ALIAS_CALLS_H
#define HOST_ALIAS_CALLS_H

#include <string.h>

#include "stream_waiter.h"

static cudaStream_t stream;

static void
fill(unsigned char *out, size_t count, unsigned seed)
{
	for (size_t i = 0; i < count; i++)
		out[i] = (unsigned char)(seed + i * 5);
}

/* One copy call under test: a name for the failure and the call. */
typedef cudaError_t (*copy_fn)(void *dst, const void *src, size_t bytes,
    cudaMemcpyKind kind);

static cudaError_t
call_memcpy(void *dst, const void *src, size_t bytes, cudaMemcpyKind kind)
{
	return (cudaMemcpy(dst, src, bytes, kind));
}

static cudaError_t
call_memcpy_async(void *dst, const void *src, size_t bytes, cudaMemcpyKind kind)
{
	return (cudaMemcpyAsync(dst, src, bytes, kind, stream));
}

/* A copy of one row of the rows calls: width = bytes, one row. */
static cudaError_t
call_memcpy2d(void *dst, const void *src, size_t bytes, cudaMemcpyKind kind)
{
	return (cudaMemcpy2D(dst, BYTES, src, BYTES, bytes, 1, kind));
}

static cudaError_t
call_memcpy2d_async(void *dst, const void *src, size_t bytes, cudaMemcpyKind kind)
{
	return (cudaMemcpy2DAsync(dst, BYTES, src, BYTES, bytes, 1, kind,
	    stream));
}

static void
sync_all(void)
{
	CHECK_EQ(cudaStreamSynchronize(stream), cudaSuccess);
}

/* host buffer <-> the alias at an offset, with the kind that names the
 * direction and with the default one; the bytes around the span stay zero. */
static void
check_roundtrip(copy_fn copy, void *host, void *alias, unsigned seed)
{
	static const cudaMemcpyKind to_device[] = {
		cudaMemcpyHostToDevice, cudaMemcpyDefault };
	static const cudaMemcpyKind to_host[] = {
		cudaMemcpyDeviceToHost, cudaMemcpyDefault };
	unsigned char in[BYTES], got[BYTES];

	fill(in, sizeof(in), seed);
	for (size_t k = 0; k < 2; k++) {
		/* host buffer -> the alias, at an offset */
		memset(host, 0, BYTES);
		CHECK_EQ(copy((char *)alias + OFFSET, in, SPAN, to_device[k]),
		    cudaSuccess);
		sync_all();
		CHECK_EQ(memcmp((char *)host + OFFSET, in, SPAN), 0);
		CHECK_EQ(((unsigned char *)host)[OFFSET - 1], 0);
		CHECK_EQ(((unsigned char *)host)[OFFSET + SPAN], 0);
		/* the alias -> a plain host buffer, at an offset */
		memset(got, 0, sizeof(got));
		CHECK_EQ(copy(got, (char *)alias + OFFSET, SPAN, to_host[k]),
		    cudaSuccess);
		sync_all();
		CHECK_EQ(memcmp(got, in, SPAN), 0);
		CHECK_EQ(got[SPAN], 0);
	}
}

#endif
