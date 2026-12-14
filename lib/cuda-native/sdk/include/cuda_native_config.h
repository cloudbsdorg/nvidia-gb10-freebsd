/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native_config.h> - the fixes this tree applies for its clang (Track
 * #2804).  mksdk.sh replaces this file in a built tree with the answers of its
 * probes; this copy, with every fix applied, is what a header read straight
 * from the source gets.
 */
#ifndef CUDA_NATIVE_CONFIG_H_
#define CUDA_NATIVE_CONFIG_H_

/* 1: cuda_runtime.h includes <limits.h> first, for a wrapper that lacks <climits>. */
#define CUDA_NATIVE_FIX_LIMITS_HEADER 1

#endif /* CUDA_NATIVE_CONFIG_H_ */
