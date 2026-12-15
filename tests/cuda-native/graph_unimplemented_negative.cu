// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// graph_unimplemented_negative.cu - a link that must fail (Track #2433).
// The graph entry points are declared, so that ggml-cuda compiles, and
// libcudart does not define them yet.  A call to one is a link error that
// names the function, never a silent success.  When libcudart defines
// cudaGraphLaunch this link succeeds and the suite says so: replace this
// check with a test of what the function does.

#include <cuda_runtime.h>

int main(void)
{
	return (int)cudaGraphLaunch((cudaGraphExec_t)nullptr, cudaStreamPerThread);
}
