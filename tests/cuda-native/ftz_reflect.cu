// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// ftz_reflect.cu - the device link and the flush-to-zero mode (Track #2433).
// k_ftz stores what __nvvm_reflect("__CUDA_FTZ") answers, so the PTX of the
// kernel says which mode the compile resolved it to: 1 with -use_fast_math
// (-fcuda-flush-denormals-to-zero), 0 without.  It also stores the answer for
// "__CUDA_ARCH", which the pass resolves to the architecture number whatever
// the mode: a nonzero value shows that the pass ran, so a 0 for the flush
// mode is an answer and not an unknown name.  k_math calls two libdevice
// functions that no instruction replaces, so libdevice.10.bc is linked into
// the module in both modes: without it each call is an external function.
#include <cuda_runtime.h>

// The two answers go to two pointers, so each is one scalar store in the PTX.
extern "C" __global__ void k_ftz(int *flush, int *arch)
{
	*flush = __nvvm_reflect("__CUDA_FTZ");
	*arch = __nvvm_reflect("__CUDA_ARCH");
}

extern "C" __global__ void k_math(float *out, const float *in)
{
	out[0] = lgammaf(in[0]) + erfcinvf(in[1]);
}
