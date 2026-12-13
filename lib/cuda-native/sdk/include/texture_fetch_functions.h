/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <texture_fetch_functions.h> - cuda-native SDK (Track #2433).  clang's CUDA
 * runtime wrapper includes this header by name.
 *
 * This header is the answer to "where did the legacy texture API go".  The
 * texture-reference API, tex1Dfetch(texture<T, ...>, x) and its relatives
 * on a texture<> object declared at file scope, was removed in CUDA 13, so
 * nothing is declared here.  The texture-object API, tex1Dfetch<T>(
 * cudaTextureObject_t, x), is in <texture_indirect_functions.h>, which clang
 * implements with its own texture intrinsics.
 */
/* Checked on every inclusion, even after clang's wrapper included the header. */
#if defined(__CUDA_LEGACY_TEXTURE__)
#error "the legacy texture-reference API was removed in CUDA 13 (this SDK is CUDA 13): use cudaTextureObject_t and tex1Dfetch<T>(object, x) from texture_indirect_functions.h"
#endif

#ifndef CUDA_NATIVE_TEXTURE_FETCH_FUNCTIONS_H_
#define CUDA_NATIVE_TEXTURE_FETCH_FUNCTIONS_H_

/* 1 when texture references exist at this API level; they do not. */
#define CUDA_NATIVE_LEGACY_TEXTURE_REFERENCES 0

#endif /* CUDA_NATIVE_TEXTURE_FETCH_FUNCTIONS_H_ */
