// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cg_host_shim.h - host stand-ins for the CUDA built-ins the Cooperative
// Groups headers use (Track #2433), so that cg_host_test.cpp runs the
// headers' own code for ONE thread whose coordinates the test sets.  The
// shuffles return their own operand and record the lane they were asked for;
// the vote and ballot calls return what the test sets.  This checks the
// arithmetic of ranks, sizes, masks and lanes by value; it does not check a
// warp-wide exchange, which the PTX checks of cg_test.cu cover by instruction.
#ifndef CG_HOST_SHIM_H_
#define CG_HOST_SHIM_H_

#define __device__
#define __forceinline__ inline __attribute__((always_inline))

struct dim3 {
	unsigned int x, y, z;
};

static dim3 threadIdx, blockIdx, blockDim, gridDim;
static unsigned int shim_active_mask = 0xffffffffu;
static unsigned int shim_ballot_result;
static int shim_last_src_lane;
static unsigned int shim_xor_log[8];
static unsigned int shim_xor_count;

static inline void __syncthreads() {}
static inline void __syncwarp(unsigned int = 0xffffffffu) {}
static inline void __threadfence() {}
static inline unsigned int __activemask() { return shim_active_mask; }
static inline int __popc(unsigned int v) { return __builtin_popcount(v); }
static inline unsigned int atomicAdd(unsigned int *p, unsigned int v)
{
	const unsigned int old = *p;

	*p += v;
	return old;
}
static inline int __shfl_sync(unsigned int, int var, int src, int = 32)
{
	shim_last_src_lane = src;
	return var;
}
static inline int __shfl_up_sync(unsigned int, int var, unsigned int, int = 32) { return var; }
static inline int __shfl_down_sync(unsigned int, int var, unsigned int, int = 32) { return var; }
static inline int __shfl_xor_sync(unsigned int, int var, int mask, int = 32)
{
	if (shim_xor_count < 8)
		shim_xor_log[shim_xor_count++] = (unsigned int)mask;
	return var;
}
static inline unsigned int __ballot_sync(unsigned int, int) { return shim_ballot_result; }
static inline int __any_sync(unsigned int, int predicate) { return predicate; }
static inline int __all_sync(unsigned int, int predicate) { return predicate; }

#endif // CG_HOST_SHIM_H_
