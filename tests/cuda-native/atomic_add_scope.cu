// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// atomic_add_scope.cu - the three atomicAdd overloads of the SDK header, one
// kernel each, so the test can read the scope of the atomic from the PTX:
// CUDA defines atomicAdd at device scope (atom.gpu), not system scope.
#include "device_atomic_functions.hpp"

extern "C" __global__ void add_int(int *p, int v) { atomicAdd(p, v); }
extern "C" __global__ void add_uint(unsigned int *p, unsigned int v) { atomicAdd(p, v); }
extern "C" __global__ void add_float(float *p, float v) { atomicAdd(p, v); }
