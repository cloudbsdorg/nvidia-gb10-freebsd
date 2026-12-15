/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/runtime.cuh> - cuda-native SDK (Track #2433).  What the CUB
 * subset needs of the CUDA runtime, and the one place a kernel is launched.
 *
 * The subset is written from the public CUB documentation (the block-wide
 * and device-wide primitives of the CUDA C++ Core Libraries): the interfaces
 * are the documented ones, the algorithms are our own.
 *
 * Test seam.  A host test defines CUB_NATIVE_HOST_EMULATION and, before it
 * includes a CUB header, defines the CUDA names the headers use itself
 * (cudaError_t, cudaStream_t, the execution-space keywords, threadIdx and
 * the other built-ins, __syncthreads) over a thread-per-lane emulator; then
 * launch() runs the blocks of a kernel on the host.  The emulator is
 * tests/cuda-native/cub_emu.h.  A build without the macro includes the
 * runtime and launches with the triple chevron.
 */
#ifndef CUB_NATIVE_DETAIL_RUNTIME_CUH_
#define CUB_NATIVE_DETAIL_RUNTIME_CUH_

#include <stddef.h>

#include <iterator>
#include <type_traits>

#if !defined(CUB_NATIVE_HOST_EMULATION)
#include <cuda_runtime.h>
#endif

namespace cub {
namespace detail {

/* The sizes every device algorithm shares, named once. */
enum : int {
	BLOCK_THREADS = 256,		/* threads of a block of a reduction or a scan */
	ITEMS_PER_THREAD = 8,		/* items one thread owns in a tile */
	TEMP_ALIGNMENT = 256		/* alignment of each part of the temporary storage */
};

/* launch: run KERNEL on a one-dimensional grid of blocks of one-dimensional
 * blocks of threads in STREAM, and return the launch error. */
template <class Kernel, class... Args>
cudaError_t launch(Kernel kernel, unsigned int blocks, unsigned int threads,
    cudaStream_t stream, Args... args)
{
#if defined(CUB_NATIVE_HOST_EMULATION)
	(void)stream;
	cub_native_emulate(kernel, blocks, threads, args...);
	return cudaSuccess;
#else
	kernel<<<blocks, threads, 0, stream>>>(args...);
	return cudaGetLastError();
#endif
}

/*
 * checked_count: the count N as a size_t, or false when it is negative.  The
 * public calls refuse a negative count with cudaErrorInvalidValue instead of
 * letting it wrap into a huge size.
 */
template <class N> inline bool checked_count(N n, size_t &out)
{
	if (std::is_signed<N>::value && n < 0)
		return false;
	out = (size_t)n;
	return true;
}

/* ceil_div: the number of parts of PART items that hold N items. */
template <class N, class P>
__host__ __device__ inline N ceil_div(N n, P part)
{
	return (n + (N)part - 1) / (N)part;
}

/*
 * temp_layout: the parts of one temporary allocation, laid out in the order
 * they are asked for.  The same code runs for the size query (a null base)
 * and for the work, so the two cannot disagree.  take<T>(count) returns the
 * part (null on a query) and advances; bytes() is the total.
 */
struct temp_layout {
	char *base;
	size_t used;

	explicit temp_layout(void *b) : base((char *)b), used(0) {}

	template <class T> T *take(size_t count)
	{
		const size_t at = (used + TEMP_ALIGNMENT - 1) /
		    TEMP_ALIGNMENT * TEMP_ALIGNMENT;

		used = at + count * sizeof(T);
		return base == NULL ? (T *)NULL : (T *)(base + at);
	}

	/* The size to report: never zero, as a null pointer answers "no storage". */
	size_t bytes() const { return used == 0 ? 1 : used; }

	/* too_small: the caller's size is below what this layout needs.  It
	 * then holds the size the layout needs, so that the caller repeats the
	 * query's answer instead of guessing: allocate that many bytes and call
	 * again. */
	bool too_small(size_t &given) const
	{
		if (given >= bytes())
			return false;
		given = bytes();
		return true;
	}
};

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_RUNTIME_CUH_ */
