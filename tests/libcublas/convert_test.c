/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * convert_test.c - the half and bfloat16 conversions of gemm_math.h against
 * the compiler's own _Float16 and __bf16: every one of the 65536 patterns
 * of each type decoded, a sweep of the float bit patterns encoded, and the
 * float on, just below and just above the midpoint of every pair of
 * neighbours (the ties, where round to nearest even is decided).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gemm_math.h"

/* A stride through the 32-bit float patterns that is odd and large, so the
 * sweep covers every exponent and many mantissas. */
#define FLOAT_STRIDE 4099u
#define PATTERNS 65536u
/* The largest finite pattern of each type: the next one is infinity. */
#define SIGN_BIT 0x8000u
#define HALF_LAST_FINITE 0x7bffu
#define BF16_LAST_FINITE 0x7f7fu

static unsigned failures;

static void
fail(const char *what, uint32_t pattern, uint32_t got, uint32_t want)
{
	if (failures++ < 10)
		printf("FAIL %s: pattern 0x%08x got 0x%08x want 0x%08x\n", what,
		    pattern, got, want);
}

/* Two floats are the same when their bits are, or both are NaN. */
static int
same_float(float a, float b)
{
	return ((a != a && b != b) || cb_float_to_bits(a) == cb_float_to_bits(b));
}

static uint16_t
want_half(float f)
{
	_Float16 h = (_Float16)f;
	uint16_t bits;

	memcpy(&bits, &h, sizeof(bits));
	return (bits);
}

static uint16_t
want_bf16(float f)
{
	__bf16 b = (__bf16)f;
	uint16_t bits;

	memcpy(&bits, &b, sizeof(bits));
	return (bits);
}

/* Both encoders agree on a float, treating every NaN as one value. */
static void
check_encode(float f, uint32_t pattern)
{
	uint16_t h = cb_float_to_half(f), wh = want_half(f);
	uint16_t b = cb_float_to_bf16(f), wb = want_bf16(f);

	if (f != f) {
		if (cb_half_to_float(h) == cb_half_to_float(h))
			fail("half of NaN", pattern, h, wh);
		if (cb_bf16_to_float(b) == cb_bf16_to_float(b))
			fail("bf16 of NaN", pattern, b, wb);
		return;
	}
	if (h != wh)
		fail("float to half", pattern, h, wh);
	if (b != wb)
		fail("float to bf16", pattern, b, wb);
}

static void
check_decode(void)
{
	uint32_t p;

	for (p = 0; p < PATTERNS; p++) {
		uint16_t bits = (uint16_t)p;
		_Float16 h;
		__bf16 b;

		memcpy(&h, &bits, sizeof(bits));
		memcpy(&b, &bits, sizeof(bits));
		if (!same_float(cb_half_to_float(bits), (float)h))
			fail("half to float", p, cb_float_to_bits(
			    cb_half_to_float(bits)), cb_float_to_bits((float)h));
		if (!same_float(cb_bf16_to_float(bits), (float)b))
			fail("bf16 to float", p, cb_float_to_bits(
			    cb_bf16_to_float(bits)), cb_float_to_bits((float)b));
	}
}

static void
check_sweep(void)
{
	uint32_t p;

	for (p = 0; p < 0xffffffffu - FLOAT_STRIDE; p += FLOAT_STRIDE)
		check_encode(cb_bits_to_float(p), p);
}

/* The ties of a type: the float halfway between two neighbouring values
 * and the floats on either side of it, for every pair of patterns.  The
 * half pair (0x7bff, 0x7c00) is the overflow tie: the midpoint of the
 * largest finite value and infinity's first step, which rounds to infinity
 * (to even).  A pair with a NaN or an infinity at its high end is skipped
 * unless it is that pair. */
static void
check_ties_of(float (*decode)(uint16_t), uint16_t last_finite)
{
	uint32_t p;

	for (p = 0; p < PATTERNS - 1; p++) {
		float a = decode((uint16_t)p), b = decode((uint16_t)(p + 1));
		int overflow = (p == last_finite || p == (last_finite | SIGN_BIT));
		float mid;

		if (a != a || b != b || (isinf(a) && !overflow))
			continue;
		if (isinf(b) && !overflow)
			continue;
		mid = isinf(b) ? (float)((double)a + ((double)a -
		    (double)decode((uint16_t)(p - 1))) / 2.0) :
		    (float)(((double)a + (double)b) / 2.0);
		check_encode(mid, p);
		check_encode(nextafterf(mid, 0.0f), p);
		check_encode(nextafterf(mid, INFINITY), p);
	}
}

static void
check_ties(void)
{
	check_ties_of(cb_half_to_float, HALF_LAST_FINITE);
	check_ties_of(cb_bf16_to_float, BF16_LAST_FINITE);
}

int
main(void)
{
	check_decode();
	check_sweep();
	check_ties();
	printf("convert_test: %u failures\n", failures);
	return (failures != 0);
}
