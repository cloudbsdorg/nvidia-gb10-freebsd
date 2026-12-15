// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// pdl_test.cu - cuda-native SDK test input (Track #2433): the device calls
// of programmatic dependent launch, cudaGridDependencySynchronize (wait for
// the grids this one depends on) and cudaTriggerProgrammaticLaunchCompletion
// (let the dependent grids start).
//
// Device side only: each kernel carries a "// isa:" line naming the PTX
// instruction it lowers to from sm_90 (griddepcontrol).  Below sm_90 the
// calls are no-ops, so the same kernels compile to no griddepcontrol and a
// dependent grid simply starts after the primary one completes, which is
// correct and not overlapped.

#include <cuda_runtime.h>

/* The header's working macro does not leak into the includer. */
#ifdef CUDA_NATIVE_PDL_FIRST_ARCH
#error "CUDA_NATIVE_PDL_FIRST_ARCH leaks from cuda_native/pdl.h: add #undef at its end"
#endif

// isa: k_pdl_wait|griddepcontrol\.wait
extern "C" __global__ void k_pdl_wait(float *out)
{
	cudaGridDependencySynchronize();
	out[0] = 1.0f;
}

// isa: k_pdl_trigger|griddepcontrol\.launch_dependents
extern "C" __global__ void k_pdl_trigger(float *out)
{
	out[0] = 2.0f;
	cudaTriggerProgrammaticLaunchCompletion();
}

// isa: k_pdl_both|griddepcontrol\.wait
// isa: k_pdl_both|griddepcontrol\.launch_dependents
extern "C" __global__ void k_pdl_both(const float *in, float *out)
{
	cudaGridDependencySynchronize();
	cudaTriggerProgrammaticLaunchCompletion();
	out[0] = in[0];
}
