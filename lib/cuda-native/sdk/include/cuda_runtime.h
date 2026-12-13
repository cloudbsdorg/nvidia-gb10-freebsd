/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_runtime.h> - cuda-native SDK (Track #2380).  The Runtime API
 * umbrella header.  clang's CUDA runtime wrapper includes it by name.
 */
#ifndef CUDA_NATIVE_CUDA_RUNTIME_H_
#define CUDA_NATIVE_CUDA_RUNTIME_H_

/*
 * The standard limits come first: the Runtime API makes INT_MAX and the other
 * limits available to device code, and clang 21's CUDA wrapper uses them in
 * its math header without including <climits> itself.
 */
#include <limits.h>

#include "host_config.h"
#include "host_defines.h"
#include "driver_types.h"
#include "vector_types.h"
#include "vector_functions.h"
#include "cuda_runtime_api.h"
#include "cuda_native_host_math.h"
/* The C++ forms of the Runtime API: typed memory, kernels, symbols. */
#include "cuda_native/runtime/templates.h"

#endif /* CUDA_NATIVE_CUDA_RUNTIME_H_ */
