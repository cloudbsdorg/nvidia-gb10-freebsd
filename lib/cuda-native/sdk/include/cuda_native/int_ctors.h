/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/int_ctors.h> - cuda-native SDK (Track #2433).  The integer
 * constructors the 8-bit and 4-bit scalar types share: each converts through
 * double (exact for every integer up to 53 bits; a wider one rounds once to
 * double first), then through the type's double constructor.  Written once so
 * that the two formats cannot drift apart.
 */
#ifndef CUDA_NATIVE_INT_CTORS_H_
#define CUDA_NATIVE_INT_CTORS_H_

#define CUDA_NATIVE_INTEGER_CTORS(NAME) \
	__host__ __device__ NAME(const short v) : NAME((double)v) {} \
	__host__ __device__ NAME(const unsigned short v) : NAME((double)v) {} \
	__host__ __device__ NAME(const int v) : NAME((double)v) {} \
	__host__ __device__ NAME(const unsigned int v) : NAME((double)v) {} \
	__host__ __device__ NAME(const long v) : NAME((double)v) {} \
	__host__ __device__ NAME(const unsigned long v) : NAME((double)v) {} \
	__host__ __device__ NAME(const long long v) : NAME((double)v) {} \
	__host__ __device__ NAME(const unsigned long long v) : NAME((double)v) {}

#endif /* CUDA_NATIVE_INT_CTORS_H_ */
