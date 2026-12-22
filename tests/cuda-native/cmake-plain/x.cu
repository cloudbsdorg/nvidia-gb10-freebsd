// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// x.cu - the source of tests/cuda-native/cmake-plain (Track #2433): one
// kernel and the launch of it, so the link is a CUDA offload link.

__global__ void k(int *p)
{
	if (p != nullptr)
		*p = 1;
}

int main()
{
	k<<<1, 1>>>(nullptr);
	return 0;
}
