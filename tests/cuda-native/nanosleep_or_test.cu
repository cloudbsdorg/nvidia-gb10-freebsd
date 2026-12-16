// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// nanosleep_or_test.cu - cuda-native SDK test input (Track #2433): the two
// device functions ggml-cuda calls that the SDK lacked, written from the CUDA
// Programming Guide and the PTX ISA reference.
//
//   __nanosleep(unsigned int ns)   suspend the thread for about ns
//                                  nanoseconds (nanosleep.u32, from sm_70)
//   atomicOr(address, value)       old = *address; *address = old | value, at
//                                  device scope, for int, unsigned int and
//                                  unsigned long long (atom.or; PTX's default
//                                  scope is the device, and no kernel has a
//                                  .sys atom)
//
// Device side only: each kernel carries a "// isa:" line naming the PTX
// instruction it lowers to, and the atomics an "// isa-no:" line that no
// atom has system scope.
#include <cuda_runtime.h>

// isa: k_nanosleep|nanosleep\.u32
extern "C" __global__ void k_nanosleep(unsigned int ns)
{
	__nanosleep(ns);
}

// isa: k_or_u32|(atom|red)(\.[a-z0-9]+)*\.or\.b32
extern "C" __global__ void k_or_u32(unsigned int *p, unsigned int v)
{
	atomicOr(p, v);
}

// isa: k_or_s32|(atom|red)(\.[a-z0-9]+)*\.or\.b32
extern "C" __global__ void k_or_s32(int *p, int v)
{
	atomicOr(p, v);
}

// isa: k_or_u64|(atom|red)(\.[a-z0-9]+)*\.or\.b64
extern "C" __global__ void k_or_u64(unsigned long long *p, unsigned long long v)
{
	atomicOr(p, v);
}

// The old value comes back: the returning form is a different PTX form.
// isa: k_or_old|atom(\.[a-z0-9]+)*\.or\.b32[[:space:]]+%r[0-9]+,
extern "C" __global__ void k_or_old(unsigned int *p, unsigned int v, unsigned int *old)
{
	*old = atomicOr(p, v);
}

// isa-no: k_or_u32|(atom|red)(\.[a-z0-9]+)*\.sys\.
// isa-no: k_or_s32|(atom|red)(\.[a-z0-9]+)*\.sys\.
// isa-no: k_or_u64|(atom|red)(\.[a-z0-9]+)*\.sys\.
// isa-no: k_or_old|(atom|red)(\.[a-z0-9]+)*\.sys\.
