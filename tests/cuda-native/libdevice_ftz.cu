// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice_ftz.cu - cuda-native toolchain test input (Track #2433): one
// single-precision multiply in the kernel and one libdevice call, so the PTX
// shows whether both follow the flush-to-zero mode of the compile.

__global__ void ftz(float *y, const float *x, float s) { y[0] = x[0] * s; y[1] = fmaxf(x[1], s); }
