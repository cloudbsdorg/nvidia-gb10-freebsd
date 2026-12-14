// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// limits.cu - the probe of limits_header (Track #2804): device code that
// calls scalbln, whose definition in clang's CUDA wrapper math header uses
// INT_MAX and INT_MIN.  A wrapper that includes <climits> compiles it with no
// help from the tree; one that does not needs cuda_runtime.h to include
// <limits.h> first.
#include <cuda_runtime.h>

__global__ void scale(double *out, double v, long n)
{
	out[0] = scalbln(v, n);
}
