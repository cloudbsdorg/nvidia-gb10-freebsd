// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// texture.cu - the probe of texture_fetch_header (Track #2804): device code
// that fetches from a texture object.  A wrapper that includes
// texture_fetch_functions.h needs the tree to carry it; one that does not
// compiles with the file absent.
#include <cuda_runtime.h>

__global__ void fetch_one(float *out, cudaTextureObject_t tex)
{
	out[0] = tex1Dfetch<float>(tex, 0);
}
