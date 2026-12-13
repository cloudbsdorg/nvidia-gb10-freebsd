// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// probe_limits.cu - device code that uses INT_MAX and INT_MIN.  The CUDA
// wrapper of clang 21 includes its math header without <climits>; the SDK's
// cuda_runtime.h includes <limits.h> first, so this compiles with any clang
// 21 (Track #2433).
#include <cuda_runtime.h>

__global__ void clamp_limits(int *out, int v)
{
	out[0] = v > INT_MAX / 2 ? INT_MAX : v;
	out[1] = v < INT_MIN / 2 ? INT_MIN : v;
}
