// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// pdl_host_negative.cu - a compile that must fail (Track #2433).  The two
// programmatic dependent launch calls are device functions, as the CUDA
// Programming Guide documents them; a host function that calls one is an
// error.  If it ever compiles, the calls have become host functions and a
// host program would run a call that has no meaning there.

#include <cuda_runtime.h>

void cn_host_caller(void)
{
	cudaGridDependencySynchronize();
	cudaTriggerProgrammaticLaunchCompletion();
}
