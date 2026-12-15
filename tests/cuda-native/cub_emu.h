// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cub_emu.h - a thread-per-lane host emulator of the CUDA names the CUB
// subset uses (Track #2433), so that cub_host_test.cpp runs the headers' own
// kernels on the host.  Include it BEFORE any <cub/...> header, with
// CUB_NATIVE_HOST_EMULATION defined (the test's compile line does).
//
// A launch runs the blocks one after the other; the threads of a block are
// std::threads that meet at a barrier on __syncthreads().  __shared__ is a
// function-local static, which is one array per kernel for all the threads of
// the running block, and is why the blocks do not run at once.  Only what the
// subset uses is emulated: no warp shuffles, no atomics, no dynamic shared
// memory.
#ifndef CUB_EMU_H_
#define CUB_EMU_H_

#include <pthread.h>

#include <thread>
#include <vector>

#define __host__
#define __device__
#define __global__
#define __shared__ static
#define __forceinline__ inline

struct dim3 {
	unsigned int x, y, z;
};

enum cudaError_enum { cudaSuccess = 0, cudaErrorInvalidValue = 1 };
typedef enum cudaError_enum cudaError_t;
typedef void *cudaStream_t;

static thread_local dim3 threadIdx;
static dim3 blockIdx, blockDim, gridDim;
static pthread_barrier_t cub_emu_barrier;

static inline void __syncthreads()
{
	pthread_barrier_wait(&cub_emu_barrier);
}

// cub_native_emulate: the host stand-in of a kernel launch.
template <class Kernel, class... Args>
static void cub_native_emulate(Kernel kernel, unsigned int blocks,
    unsigned int threads, Args... args)
{
	gridDim = dim3{ blocks, 1, 1 };
	blockDim = dim3{ threads, 1, 1 };
	for (unsigned int b = 0; b < blocks; b++) {
		std::vector<std::thread> lanes;

		blockIdx = dim3{ b, 0, 0 };
		pthread_barrier_init(&cub_emu_barrier, NULL, threads);
		for (unsigned int t = 0; t < threads; t++)
			lanes.emplace_back([=] {
				threadIdx = dim3{ t, 0, 0 };
				kernel(args...);
			});
		for (std::thread &lane : lanes)
			lane.join();
		pthread_barrier_destroy(&cub_emu_barrier);
	}
}

#endif // CUB_EMU_H_
