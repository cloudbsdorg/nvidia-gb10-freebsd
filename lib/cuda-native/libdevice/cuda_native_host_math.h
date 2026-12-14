/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_native_host_math.h - the host stand-in for the PTX instructions the
 * libdevice parts use (Track #2433, S4b).  Included by prim.h only when the
 * parts are built as host C++ for the ULP suite.  Every function here has the
 * name of the compiler builtin the device build uses, and does what the PTX
 * ISA documents the instruction to do: the IEEE operations with the rounding
 * mode in their name (add, mul, div, sqrt, rcp, fma, the cvt forms) are exact
 * to that mode, modelled with the host's directed rounding; the .approx
 * instructions are modelled to their documented maximum error (see each).
 * Nothing here is part of the device library.
 *
 * Rounding suffixes follow the builtins: rn nearest even, rz toward zero,
 * rm toward minus infinity (the API's rd), rp toward plus infinity (ru).
 * A conversion to an integer saturates and turns NaN into 0 (PTX cvt).
 */
#ifndef CUDA_NATIVE_HOST_MATH_H_
#define CUDA_NATIVE_HOST_MATH_H_

#include <cfenv>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace cn_host {

/* Sets the rounding mode for a scope and restores it. */
struct Mode {
	int saved;
	explicit Mode(int m) : saved(std::fegetround()) { std::fesetround(m); }
	~Mode() { std::fesetround(saved); }
};

/* The integer-valued double of v under rounding mode m (FE_*): the value a
 * cvt.r?i would produce before the saturation to the integer type. */
inline double integral(double v, int m)
{
	switch (m) {
	case FE_TOWARDZERO: return std::trunc(v);
	case FE_DOWNWARD: return std::floor(v);
	case FE_UPWARD: return std::ceil(v);
	default: return std::nearbyint(v);
	}
}

/* Saturating conversion of an integral double to a 32 or 64-bit integer. */
template <class I> I saturate(double v)
{
	if (v != v)
		return 0;
	const double lo = (double)std::numeric_limits<I>::min();
	const double hi = std::ldexp(1.0, std::numeric_limits<I>::digits);	/* 2^digits */
	if (v <= lo)
		return std::numeric_limits<I>::min();
	if (v >= hi)
		return std::numeric_limits<I>::max();
	return (I)v;
}

}	/* namespace cn_host */

/* The binary and the unary operations, one function per rounding mode. */
#define CN_HOST_BIN(OP, SYM, T, TAG, SUF, FE) \
	static inline T __nvvm_##OP##_##SUF##_##TAG(T a, T b) \
	{ cn_host::Mode m(FE); volatile T x = a, y = b; volatile T r = x SYM y; return r; }
#define CN_HOST_FOUR(MACRO, ...) \
	MACRO(__VA_ARGS__, rn, FE_TONEAREST) MACRO(__VA_ARGS__, rz, FE_TOWARDZERO) \
	MACRO(__VA_ARGS__, rm, FE_DOWNWARD) MACRO(__VA_ARGS__, rp, FE_UPWARD)

#define CN_HOST_FOUR0(MACRO) \
	MACRO(rn, FE_TONEAREST) MACRO(rz, FE_TOWARDZERO) MACRO(rm, FE_DOWNWARD) MACRO(rp, FE_UPWARD)

CN_HOST_FOUR(CN_HOST_BIN, add, +, float, f)
CN_HOST_FOUR(CN_HOST_BIN, add, +, double, d)
CN_HOST_FOUR(CN_HOST_BIN, mul, *, float, f)
CN_HOST_FOUR(CN_HOST_BIN, mul, *, double, d)
CN_HOST_FOUR(CN_HOST_BIN, div, /, float, f)
CN_HOST_FOUR(CN_HOST_BIN, div, /, double, d)

#define CN_HOST_UN(NAME, T, TAG, EXPR, SUF, FE) \
	static inline T __nvvm_##NAME##_##SUF##_##TAG(T a) \
	{ cn_host::Mode m(FE); volatile T x = a; volatile T r = (EXPR); return r; }
CN_HOST_FOUR(CN_HOST_UN, sqrt, float, f, std::sqrt(x))
CN_HOST_FOUR(CN_HOST_UN, sqrt, double, d, std::sqrt(x))
CN_HOST_FOUR(CN_HOST_UN, rcp, float, f, 1.0f / x)
CN_HOST_FOUR(CN_HOST_UN, rcp, double, d, 1.0 / x)

#define CN_HOST_FMA(T, TAG, SUF, FE) \
	static inline T __nvvm_fma_##SUF##_##TAG(T a, T b, T c) \
	{ cn_host::Mode m(FE); return std::fma(a, b, c); }
CN_HOST_FOUR(CN_HOST_FMA, float, f)
CN_HOST_FOUR(CN_HOST_FMA, double, d)

/* double to float under a rounding mode */
#define CN_HOST_D2F(SUF, FE) \
	static inline float __nvvm_d2f_##SUF(double a) \
	{ cn_host::Mode m(FE); volatile double x = a; volatile float r = (float)x; return r; }
CN_HOST_FOUR0(CN_HOST_D2F)

/* float or double to a 32-bit or 64-bit integer, signed and unsigned */
#define CN_HOST_F2I(NAME, SRC, DST, SUF, FE) \
	static inline DST __nvvm_##NAME##_##SUF(SRC a) \
	{ return cn_host::saturate<DST>(cn_host::integral((double)a, FE)); }
#define CN_HOST_F2I_ALL(SRC, TAG, SUF, FE) \
	CN_HOST_F2I(TAG##2i, SRC, int, SUF, FE) \
	CN_HOST_F2I(TAG##2ui, SRC, unsigned int, SUF, FE) \
	CN_HOST_F2I(TAG##2ll, SRC, long long, SUF, FE) \
	CN_HOST_F2I(TAG##2ull, SRC, unsigned long long, SUF, FE)
CN_HOST_FOUR(CN_HOST_F2I_ALL, double, d)
CN_HOST_FOUR(CN_HOST_F2I_ALL, float, f)

/* integer to float or double under a rounding mode */
#define CN_HOST_I2F(NAME, SRC, DST, SUF, FE) \
	static inline DST __nvvm_##NAME##_##SUF(SRC a) \
	{ cn_host::Mode m(FE); volatile SRC x = a; volatile DST r = (DST)x; return r; }
#define CN_HOST_I2F_ALL(SUF, FE) \
	CN_HOST_I2F(i2f, int, float, SUF, FE) \
	CN_HOST_I2F(ui2f, unsigned int, float, SUF, FE) \
	CN_HOST_I2F(ll2f, long long, float, SUF, FE) \
	CN_HOST_I2F(ull2f, unsigned long long, float, SUF, FE) \
	CN_HOST_I2F(ll2d, long long, double, SUF, FE) \
	CN_HOST_I2F(ull2d, unsigned long long, double, SUF, FE)
CN_HOST_FOUR0(CN_HOST_I2F_ALL)

/*
 * The approximate instructions.  The PTX ISA documents a maximum error for
 * each (ex2.approx.f32: 2 ulp; lg2.approx.f32: 2^-22 absolute on (0.5, 2),
 * 2^-22 relative elsewhere; rcp.approx.f32: 1 ulp; div.approx.f32: 2 ulp;
 * sin and cos .approx.f32: 2^-20.5 absolute on [-2 pi, 2 pi]).  The models
 * return a faithful rounding of the exact value (the float below, the nearest or
 * the float above, by a hash of the argument): inside the documented bound, deterministic, and enough to find a formula that treats the
 * instruction as exact.  Where the hardware really sits inside its bound is
 * measured by the device row of the test boot, not here.
 */
namespace cn_host {

/* What the model of an approximate instruction returns for an argument. */
enum { CN_JITTER_DOWN, CN_JITTER_EXACT, CN_JITTER_UP, CN_JITTER_CHOICES };

inline unsigned jitter(float x)
{
	unsigned b;
	std::memcpy(&b, &x, sizeof b);
	b ^= b >> 15;
	b *= 0x2c1b3c6dU;
	b ^= b >> 12;
	return b % CN_JITTER_CHOICES;
}

/* A faithful rounding of the exact value e: the float below, the nearest, or
 * the float above, chosen by the jitter of x.  It is always within one ulp of
 * e, which is inside every bound modelled here. */
inline float perturb(double e, float x)
{
	float nearest = (float)e;
	if (!std::isfinite(nearest) || nearest == 0.0f)
		return nearest;
	float down = (double)nearest > e ? std::nextafter(nearest, -INFINITY) : nearest;
	float up = (double)down < e ? std::nextafter(down, INFINITY) : down;
	unsigned j = jitter(x);
	return j == CN_JITTER_DOWN ? down : j == CN_JITTER_UP ? up : nearest;
}

}	/* namespace cn_host */

static inline float __nvvm_ex2_approx_f(float x) { return cn_host::perturb(std::exp2((double)x), x); }
static inline float __nvvm_lg2_approx_f(float x) { return cn_host::perturb(std::log2((double)x), x); }
static inline float __nvvm_sin_approx_f(float x) { return cn_host::perturb(std::sin((double)x), x); }
static inline float __nvvm_cos_approx_f(float x) { return cn_host::perturb(std::cos((double)x), x); }
static inline float __nvvm_rcp_approx_ftz_f(float x)
{
	/* .ftz: a subnormal input is a zero and a subnormal result is a zero of the same sign */
	if (std::fabs(x) < FLT_MIN)
		return std::copysign(INFINITY, x);
	float r = cn_host::perturb(1.0 / (double)x, x);
	return std::fabs(r) < FLT_MIN ? std::copysign(0.0f, r) : r;
}
static inline float __nvvm_div_approx_f(float a, float b)
{
	/* div.approx: a * (1/b); zero for |b| in (2^126, 2^128) unless a is infinite (then NaN) */
	if (std::isnan(a) || std::isnan(b))
		return NAN;
	if (std::fabs(b) > 0x1p126f && std::isfinite(b))
		return std::isinf(a) ? NAN : std::copysign(0.0f, a * b);
	return cn_host::perturb((double)a / (double)b, b);
}

#endif /* CUDA_NATIVE_HOST_MATH_H_ */
