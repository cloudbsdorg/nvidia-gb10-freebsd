// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// probe_texture.cu - device code that fetches from a texture object.  The
// CUDA wrapper of clang 21 includes texture_fetch_functions.h
// unconditionally; the SDK carries it (the legacy texture-reference API is
// gone in CUDA 13) and the object API comes from texture_indirect_functions.h
// (Track #2433).
#include <cuda_runtime.h>

__global__ void fetch_one(float *out, cudaTextureObject_t tex)
{
	out[0] = tex1Dfetch<float>(tex, 0);
}
