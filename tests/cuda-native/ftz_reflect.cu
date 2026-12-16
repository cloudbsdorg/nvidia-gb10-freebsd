// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// ftz_reflect.cu - the device link and the flush-to-zero mode (Track #2433).
// k_ftz stores what __nvvm_reflect("__CUDA_FTZ") answers, so the PTX of the
// kernel says which mode the compile resolved it to: 1 with
// -use_fast_math (-fcuda-flush-denormals-to-zero), 0 without.  k_math calls
// two libdevice functions, so libdevice.10.bc is linked into the module in
// both modes.
#include <cuda_runtime.h>

extern "C" __global__ void k_ftz(int *out)
{
	out[0] = __nvvm_reflect("__CUDA_FTZ");
}

extern "C" __global__ void k_math(float *out, const float *in)
{
	out[0] = sinf(in[0]) + expf(in[1]);
}
