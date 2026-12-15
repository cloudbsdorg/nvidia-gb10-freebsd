/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/dp4a.h> - cuda-native SDK (Track #2433).  The integer dot
 * products of the CUDA Math API, included by <cuda_runtime.h>, written
 * from the CUDA Programming Guide and the PTX ISA reference:
 *
 *   __dp4a(a, b, c)     four 8-bit lanes of a times the four of b, summed
 *                       into the 32-bit c
 *   __dp2a_lo(a, b, c)  two 16-bit lanes of a times the bytes 0 and 1 of b,
 *                       summed into c
 *   __dp2a_hi(a, b, c)  the same with the bytes 2 and 3 of b
 *
 * The int forms read every lane as signed (dp4a.s32.s32, dp2a.s32.s32), the
 * unsigned int forms as unsigned (dp4a.u32.u32, dp2a.u32.u32).  The sum
 * wraps in 32 bits; there is no saturation.  The instructions exist from
 * sm_61.  Below that, and on the host, the lanes are summed in software, so
 * a kernel gives the same answer on every target.  CUDA_NATIVE_DP4A_SOFTWARE
 * makes the device take the software form too (the test uses it to compare
 * the two on one architecture).
 */
#ifndef CUDA_NATIVE_DP4A_H_
#define CUDA_NATIVE_DP4A_H_

#if defined(__cplusplus)

#include "host_defines.h"

/* clang's CUDA wrapper defines __CUDA_ARCH__ as 9999 while it reads
 * <cuda_runtime.h> in a host compile (and __NVPTX__ is defined there too), so
 * the device is told by an architecture below that placeholder. */
#define CUDA_NATIVE_WRAPPER_HOST_ARCH 9999
#define CUDA_NATIVE_DP4A_FIRST_ARCH 610
#if defined(__CUDA_ARCH__) && (__CUDA_ARCH__ >= CUDA_NATIVE_DP4A_FIRST_ARCH) && \
    (__CUDA_ARCH__ < CUDA_NATIVE_WRAPPER_HOST_ARCH) && \
    !defined(CUDA_NATIVE_DP4A_SOFTWARE)
#define CUDA_NATIVE_HAS_DP4A 1
#else
#define CUDA_NATIVE_HAS_DP4A 0
#endif

namespace cuda_native {
namespace dp {

/* The number of lanes and the width of each (named once). */
enum {
	BYTE_BITS = 8,
	BYTE_MASK = 0xFF,
	BYTE_SIGN = 1 << (BYTE_BITS - 1),	/* the sign bit of a byte lane */
	HALF_BITS = 16,
	HALF_MASK = 0xFFFF,
	HALF_SIGN = 1 << (HALF_BITS - 1),	/* the sign bit of a 16-bit lane */
	DP4A_LANES = 4,
	DP2A_LANES = 2,
	HI_BYTE_FIRST = 2	/* the first byte of b that __dp2a_hi reads */
};

/* One lane, read as signed or as unsigned, as a 32-bit value that wraps in
 * the sum: a signed lane is sign-extended, so its product is the two's
 * complement of the signed product. */
template <class T> struct lane;

template <> struct lane<int> {
	__host__ __device__ static unsigned int byte(unsigned int w, int i)
	{
		unsigned int v = (w >> (BYTE_BITS * i)) & BYTE_MASK;

		return (v ^ BYTE_SIGN) - BYTE_SIGN;
	}
	__host__ __device__ static unsigned int half(unsigned int w, int i)
	{
		unsigned int v = (w >> (HALF_BITS * i)) & HALF_MASK;

		return (v ^ HALF_SIGN) - HALF_SIGN;
	}
};

template <> struct lane<unsigned int> {
	__host__ __device__ static unsigned int byte(unsigned int w, int i)
	{
		return (w >> (BYTE_BITS * i)) & BYTE_MASK;
	}
	__host__ __device__ static unsigned int half(unsigned int w, int i)
	{
		return (w >> (HALF_BITS * i)) & HALF_MASK;
	}
};

/* The sums, in unsigned arithmetic (a wrap is defined there; a signed
 * product of two sign-extended lanes has the same low 32 bits). */
template <class T>
__host__ __device__ __forceinline__ unsigned int soft4(unsigned int a,
    unsigned int b, unsigned int c)
{
	unsigned int sum = c;

	for (int i = 0; i < DP4A_LANES; i++)
		sum += lane<T>::byte(a, i) * lane<T>::byte(b, i);
	return sum;
}

template <class T>
__host__ __device__ __forceinline__ unsigned int soft2(unsigned int a,
    unsigned int b, unsigned int c, int first_byte)
{
	unsigned int sum = c;

	for (int i = 0; i < DP2A_LANES; i++)
		sum += lane<T>::half(a, i) * lane<T>::byte(b, first_byte + i);
	return sum;
}

} /* namespace dp */
} /* namespace cuda_native */

/* ---- __dp4a --------------------------------------------------------------- */
__host__ __device__ __forceinline__ int __dp4a(int a, int b, int c)
{
#if CUDA_NATIVE_HAS_DP4A
	int d;

	asm("dp4a.s32.s32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return (int)cuda_native::dp::soft4<int>((unsigned int)a, (unsigned int)b,
	    (unsigned int)c);
#endif
}

__host__ __device__ __forceinline__ unsigned int __dp4a(unsigned int a,
    unsigned int b, unsigned int c)
{
#if CUDA_NATIVE_HAS_DP4A
	unsigned int d;

	asm("dp4a.u32.u32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return cuda_native::dp::soft4<unsigned int>(a, b, c);
#endif
}

/* ---- __dp2a_lo and __dp2a_hi ---------------------------------------------- */
__host__ __device__ __forceinline__ int __dp2a_lo(int a, int b, int c)
{
#if CUDA_NATIVE_HAS_DP4A
	int d;

	asm("dp2a.lo.s32.s32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return (int)cuda_native::dp::soft2<int>((unsigned int)a, (unsigned int)b,
	    (unsigned int)c, 0);
#endif
}

__host__ __device__ __forceinline__ unsigned int __dp2a_lo(unsigned int a,
    unsigned int b, unsigned int c)
{
#if CUDA_NATIVE_HAS_DP4A
	unsigned int d;

	asm("dp2a.lo.u32.u32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return cuda_native::dp::soft2<unsigned int>(a, b, c, 0);
#endif
}

__host__ __device__ __forceinline__ int __dp2a_hi(int a, int b, int c)
{
#if CUDA_NATIVE_HAS_DP4A
	int d;

	asm("dp2a.hi.s32.s32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return (int)cuda_native::dp::soft2<int>((unsigned int)a, (unsigned int)b,
	    (unsigned int)c, cuda_native::dp::HI_BYTE_FIRST);
#endif
}

__host__ __device__ __forceinline__ unsigned int __dp2a_hi(unsigned int a,
    unsigned int b, unsigned int c)
{
#if CUDA_NATIVE_HAS_DP4A
	unsigned int d;

	asm("dp2a.hi.u32.u32 %0, %1, %2, %3;" : "=r"(d) : "r"(a), "r"(b), "r"(c));
	return d;
#else
	return cuda_native::dp::soft2<unsigned int>(a, b, c,
	    cuda_native::dp::HI_BYTE_FIRST);
#endif
}

/* The working macros stay inside this header. */
#undef CUDA_NATIVE_HAS_DP4A
#undef CUDA_NATIVE_DP4A_FIRST_ARCH
#undef CUDA_NATIVE_WRAPPER_HOST_ARCH

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_DP4A_H_ */
