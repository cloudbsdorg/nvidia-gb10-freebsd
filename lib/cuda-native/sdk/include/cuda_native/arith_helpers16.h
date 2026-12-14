/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/arith_helpers16.h> - cuda-native SDK (Track #2433).  The
 * helpers of a 16-bit family's arithmetic, written once so that the two
 * families cannot drift apart: the device blocks (add/sub/mul and their
 * saturating forms, fma, division), the binary32 blocks and neg/abs.  The
 * saturating clamp and the binary32 saturating operations live in sat16.h.
 * A family invokes these inside its namespace with its types, the
 * instruction suffix of its format and its conversion functions.
 */
#ifndef CUDA_NATIVE_ARITH_HELPERS16_H_
#define CUDA_NATIVE_ARITH_HELPERS16_H_

#include "sat16.h"

/*
 * CUDA_NATIVE_ARITH_ADDSUB_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX): the device
 * add, sub and mul instructions without their saturating forms.  SUFFIX is
 * the PTX type of the family (f16 or bf16).  bfloat16's PTX has no .sat
 * forms, so a family that needs them adds the binary32 ones below.
 */
#define CUDA_NATIVE_ARITH_ADDSUB_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	__device__ __forceinline__ SCALAR add(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("add.rn." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR sub(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("sub.rn." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR mul(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("mul.rn." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ PAIR add(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("add.rn." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR sub(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("sub.rn." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR mul(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("mul.rn." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	}

/*
 * CUDA_NATIVE_ARITH_ADDSUB_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX): the
 * saturating device add, sub and mul, for a format whose PTX has them
 * (half, from sm_53).
 */
#define CUDA_NATIVE_ARITH_ADDSUB_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	__device__ __forceinline__ SCALAR add_sat(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("add.rn.sat." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR sub_sat(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("sub.rn.sat." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR mul_sat(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("mul.rn.sat." SUFFIX " %0, %1, %2;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ PAIR add_sat(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("add.rn.sat." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR sub_sat(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("sub.rn.sat." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR mul_sat(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("mul.rn.sat." SUFFIX "x2" " %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	}

/*
 * CUDA_NATIVE_ARITH_ADDSUB(SCALAR, RAW, PAIR, PRAW, SUFFIX): the whole
 * device add/sub/mul block of a family whose PTX has the .sat forms.
 */
#define CUDA_NATIVE_ARITH_ADDSUB(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	CUDA_NATIVE_ARITH_ADDSUB_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	CUDA_NATIVE_ARITH_ADDSUB_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX)

/*
 * CUDA_NATIVE_ARITH_FMA_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX): the device
 * fused multiply-add without its saturating form.
 */
#define CUDA_NATIVE_ARITH_FMA_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	__device__ __forceinline__ SCALAR fma(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		RAW r; \
		asm("fma.rn." SUFFIX " %0, %1, %2, %3;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x), "h"(addend.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ PAIR fma(PAIR a, PAIR b, PAIR addend) \
	{ \
		PRAW r; \
		asm("fma.rn." SUFFIX "x2" " %0, %1, %2, %3;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b)), "r"(packed(addend))); \
		return PAIR(r); \
	}

/*
 * CUDA_NATIVE_ARITH_FMA_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX): the
 * saturating device fused multiply-add, for a format whose PTX has it
 * (half, from sm_53).
 */
#define CUDA_NATIVE_ARITH_FMA_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	__device__ __forceinline__ SCALAR fma_sat(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		RAW r; \
		asm("fma.rn.sat." SUFFIX " %0, %1, %2, %3;" : "=h"(r.x) \
		    : "h"(a.__x), "h"(b.__x), "h"(addend.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ PAIR fma_sat(PAIR a, PAIR b, PAIR addend) \
	{ \
		PRAW r; \
		asm("fma.rn.sat." SUFFIX "x2" " %0, %1, %2, %3;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b)), "r"(packed(addend))); \
		return PAIR(r); \
	}

/*
 * CUDA_NATIVE_ARITH_FMA(SCALAR, RAW, PAIR, PRAW, SUFFIX): the whole device
 * fused multiply-add block of a family whose PTX has the .sat form.
 */
#define CUDA_NATIVE_ARITH_FMA(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	CUDA_NATIVE_ARITH_FMA_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX) \
	CUDA_NATIVE_ARITH_FMA_SAT_PTX(SCALAR, RAW, PAIR, PRAW, SUFFIX)

/*
 * CUDA_NATIVE_ARITH_DIV_FLOAT(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR): the
 * device division, in binary32, of both families: PTX has no half division
 * (the half-precision instructions are add, sub, mul, fma, neg, abs, min,
 * max, tanh and ex2), so half and bfloat16 both divide in binary32 and
 * narrow once.
 */
#define CUDA_NATIVE_ARITH_DIV_FLOAT(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR) \
	__device__ __forceinline__ SCALAR div(SCALAR a, SCALAR b) \
	{ \
		return F2S(TOFLOAT(a) / TOFLOAT(b)); \
	} \
	__device__ __forceinline__ PAIR div(PAIR a, PAIR b) \
	{ \
		return F2PAIR(TOFLOAT(low(a)) / TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) / TOFLOAT(high(b))); \
	}

/*
 * CUDA_NATIVE_ARITH_HOST_ADDSUB(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR): the
 * binary32 add/sub/mul helpers and the wrappers the public names call.
 */
#define CUDA_NATIVE_ARITH_HOST_ADDSUB(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR) \
	__host__ __device__ __forceinline__ SCALAR add_host(SCALAR a, SCALAR b) \
	{ \
		return F2S(TOFLOAT(a) + TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ SCALAR sub_host(SCALAR a, SCALAR b) \
	{ \
		return F2S(TOFLOAT(a) - TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ SCALAR mul_host(SCALAR a, SCALAR b) \
	{ \
		return F2S(TOFLOAT(a) * TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ PAIR add_host(PAIR a, PAIR b) \
	{ \
		return F2PAIR(TOFLOAT(low(a)) + TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) + TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR sub_host(PAIR a, PAIR b) \
	{ \
		return F2PAIR(TOFLOAT(low(a)) - TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) - TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR mul_host(PAIR a, PAIR b) \
	{ \
		return F2PAIR(TOFLOAT(low(a)) * TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) * TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ SCALAR add(SCALAR a, SCALAR b) \
	{ \
		return add_host(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR add_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) + TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ SCALAR sub(SCALAR a, SCALAR b) \
	{ \
		return sub_host(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR sub_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) - TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ SCALAR mul(SCALAR a, SCALAR b) \
	{ \
		return mul_host(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR mul_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) * TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ PAIR add(PAIR a, PAIR b) \
	{ \
		return add_host(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR add_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) + TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) + TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR sub(PAIR a, PAIR b) \
	{ \
		return sub_host(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR sub_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) - TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) - TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR mul(PAIR a, PAIR b) \
	{ \
		return mul_host(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR mul_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) * TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) * TOFLOAT(high(b))); \
	}

/*
 * CUDA_NATIVE_ARITH_HOST_FMA(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR): the
 * binary32 fused multiply-add and its saturating form.
 */
#define CUDA_NATIVE_ARITH_HOST_FMA(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR) \
	__host__ __device__ __forceinline__ SCALAR fma_host(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		return F2S(__builtin_fmaf(TOFLOAT(a), \
		    TOFLOAT(b), TOFLOAT(addend))); \
	} \
	__host__ __device__ __forceinline__ PAIR fma_host(PAIR a, PAIR b, \
	    PAIR addend) \
	{ \
		return F2PAIR(__builtin_fmaf(TOFLOAT(low(a)), TOFLOAT(low(b)), \
		    TOFLOAT(low(addend))), __builtin_fmaf(TOFLOAT(high(a)), \
		    TOFLOAT(high(b)), TOFLOAT(high(addend)))); \
	} \
	__host__ __device__ __forceinline__ SCALAR fma(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		return fma_host(a, b, addend); \
	} \
	__host__ __device__ __forceinline__ SCALAR fma_sat(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		return sat_host(__builtin_fmaf(TOFLOAT(a), TOFLOAT(b), \
		    TOFLOAT(addend))); \
	} \
	__host__ __device__ __forceinline__ PAIR fma(PAIR a, PAIR b, \
	    PAIR addend) \
	{ \
		return fma_host(a, b, addend); \
	} \
	__host__ __device__ __forceinline__ PAIR fma_sat(PAIR a, PAIR b, \
	    PAIR addend) \
	{ \
		return sat_pair_host(__builtin_fmaf(TOFLOAT(low(a)), \
		    TOFLOAT(low(b)), TOFLOAT(low(addend))), \
		    __builtin_fmaf(TOFLOAT(high(a)), TOFLOAT(high(b)), \
		    TOFLOAT(high(addend)))); \
	}

/*
 * CUDA_NATIVE_ARITH_HOST_DIV(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR): the
 * binary32 division.
 */
#define CUDA_NATIVE_ARITH_HOST_DIV(SCALAR, PAIR, TOFLOAT, F2S, F2PAIR) \
	__host__ __device__ __forceinline__ SCALAR div_host(SCALAR a, SCALAR b) \
	{ \
		return F2S(TOFLOAT(a) / TOFLOAT(b)); \
	} \
	__host__ __device__ __forceinline__ PAIR div_host(PAIR a, PAIR b) \
	{ \
		return F2PAIR(TOFLOAT(low(a)) / TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) / TOFLOAT(high(b))); \
	} \
	__host__ __device__ __forceinline__ SCALAR div(SCALAR a, SCALAR b) \
	{ \
		return div_host(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR div(PAIR a, PAIR b) \
	{ \
		return div_host(a, b); \
	}

/*
 * CUDA_NATIVE_ARITH_NEGABS(SCALAR, RAW, PAIR, PRAW): the sign bit's xor and
 * and, on every arch.
 */
#define CUDA_NATIVE_ARITH_NEGABS(SCALAR, RAW, PAIR, PRAW) \
	__host__ __device__ __forceinline__ SCALAR neg(SCALAR a) \
	{ \
		RAW r; \
		r.x = (unsigned short)(a.__x ^ 0x8000u); \
		return SCALAR(r); \
	} \
	__host__ __device__ __forceinline__ SCALAR abs(SCALAR a) \
	{ \
		RAW r; \
		r.x = (unsigned short)(a.__x & 0x7FFFu); \
		return SCALAR(r); \
	} \
	__host__ __device__ __forceinline__ PAIR neg(PAIR a) \
	{ \
		PRAW r; \
		r.x = packed(a) ^ 0x80008000u; \
		return PAIR(r); \
	} \
	__host__ __device__ __forceinline__ PAIR abs(PAIR a) \
	{ \
		PRAW r; \
		r.x = packed(a) & 0x7FFF7FFFu; \
		return PAIR(r); \
	}

#endif /* CUDA_NATIVE_ARITH_HELPERS16_H_ */
