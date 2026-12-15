// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// launch_cfg_negative.cu - a compile that must fail (Track #2433).
// cudaLaunchKernelEx takes the kernel's own parameter list: a call with one
// argument too few is refused with a message that says so.  If it ever
// compiles, the template has lost the kernel's type and would pass an
// incomplete argument array to the runtime.

#include <cuda_runtime.h>

__global__ void k_two(int a, float b)
{
	(void)a;
	(void)b;
}

cudaError_t cn_short_call(const cudaLaunchConfig_t *cfg)
{
	return cudaLaunchKernelEx(cfg, k_two, 1);
}
