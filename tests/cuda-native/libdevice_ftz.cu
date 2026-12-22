// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice_ftz.cu - cuda-native toolchain test input (Track #2433): one
// single-precision multiply in the kernel and three libdevice calls (fmaxf,
// lowered by the compiler; sqrtf and __fadd_rz, which name their PTX
// instruction), so the PTX shows whether all of them follow the
// flush-to-zero mode of the compile.

__global__ void ftz(float *y, const float *x, float s)
{
	y[0] = x[0] * s;
	y[1] = fmaxf(x[1], s);
	y[2] = sqrtf(x[2]);
	y[3] = __fadd_rz(x[3], s);
}
