/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/trig_reduce.inc - argument reduction for the trigonometric functions
 * (Track #2433, S4b): x = q pi/2 + r with |r| <= pi/4, for every finite
 * double, by the Payne-Hanek method (M. Payne and R. Hanek, 1983; public
 * mathematics): x = m 2^e with m a 53-bit integer, so x 2/pi mod 4 needs
 * only the bits of 2/pi from position e - 1 on; a 192-bit window of them
 * times m gives the quadrant and the fraction with at least 130 good bits,
 * which is more than the 2^-62 closest approach of a double to a multiple of
 * pi/2 can cost.  The bits of 2/pi are the table of tables.inc.
 */

/* The table of 2/pi has 20 limbs (1280 bits, enough for the largest exponent plus a 192-bit window: three limbs). */
enum { CN_LIMB_BITS = 64, CN_HALF_LIMB = 32 };
/* The product m * W keeps the integer bits of weight 1 and 2 at bits 190, 191. */
enum { CN_PH_QUAD_SHIFT = 62, CN_PH_QUAD_MASK = 3 };
static const cn_u64 CN_PH_FRAC_MASK = (1ULL << CN_PH_QUAD_SHIFT) - 1;

/* 64 bits of 2/pi starting at 1-based bit position i (b1 is the first bit
 * after the point); positions below 1 read as zero. */
CN_INL cn_u64 cn_ph_bits(int i)
{
	if (i < 1) {
		if (i <= 1 - CN_LIMB_BITS)
			return 0;
		return cn_ph_bits(1) >> (1 - i);
	}
	int p = i - 1, limb = p / CN_LIMB_BITS, off = p % CN_LIMB_BITS;
	cn_u64 v = CN_TWO_OVER_PI_BITS[limb] << off;
	if (off)
		v |= CN_TWO_OVER_PI_BITS[limb + 1] >> (CN_LIMB_BITS - off);
	return v;
}

/* The 128-bit product of two 64-bit values. */
struct cn_u128 {
	cn_u64 hi, lo;
};
CN_INL cn_u128 cn_mul64(cn_u64 a, cn_u64 b)
{
	cn_u64 al = a & CN_LO32, ah = a >> CN_HALF_LIMB, bl = b & CN_LO32, bh = b >> CN_HALF_LIMB;
	cn_u64 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	cn_u64 mid = (ll >> CN_HALF_LIMB) + (lh & CN_LO32) + (hl & CN_LO32);
	cn_u128 r;
	r.lo = (ll & CN_LO32) | (mid << CN_HALF_LIMB);
	r.hi = hh + (lh >> CN_HALF_LIMB) + (hl >> CN_HALF_LIMB) + (mid >> CN_HALF_LIMB);
	return r;
}

/* The value of a 32-bit chunk c at weight 2^w, exactly. */
CN_INL double cn_chunk(cn_u64 c, int w) { return cn_scalbn((double)c, w); }

/* Adds the 64-bit limb v, of weight 2^-w for its top bit's place (the limb
 * as an integer times 2^-w), to the double-double acc, in two exact halves. */
CN_INL cn_dd cn_ph_accumulate(cn_dd acc, cn_u64 v, int w)
{
	acc = cn_dd_add_d(acc, cn_chunk(v & CN_LO32, -w));
	return cn_dd_add_d(acc, cn_chunk(v >> CN_HALF_LIMB, CN_HALF_LIMB - w));
}

/* Reduces a finite x with |x| >= pi/4: returns the quadrant q = round(2x/pi)
 * mod 4 and sets *r to x - q pi/2 (|r| <= pi/4 + rounding). */
CN_INL int cn_trig_reduce_large(double x, cn_dd *r)
{
	cn_u64 b = cn_bits(x);
	int ex = cn_exp_field(x) - CN_D_BIAS;		/* |x| >= 0.78: normal */
	cn_u64 m = (b & CN_D_FRAC_MASK) | (1ULL << CN_D_FRAC_BITS);
	int e = ex - CN_D_FRAC_BITS;			/* x = m 2^e */
	int i0 = e - 1;					/* first bit of 2/pi that matters */
	cn_u64 w0 = cn_ph_bits(i0), w1 = cn_ph_bits(i0 + CN_LIMB_BITS), w2 = cn_ph_bits(i0 + 2 * CN_LIMB_BITS);
	cn_u128 t0 = cn_mul64(m, w0), t1 = cn_mul64(m, w1), t2 = cn_mul64(m, w2);
	cn_u64 p0 = t2.lo;
	cn_u64 p1 = t2.hi + t1.lo;
	cn_u64 c1 = p1 < t2.hi;
	cn_u64 p2 = t1.hi + t0.lo;
	p2 += c1;		/* the carry out of p2 has weight 4: it does not matter */
	/* p2 holds product bits 128..191: bits 190 and 191 are the quadrant, the
	 * rest and p1, p0 are the fraction (weights 2^-1 ... 2^-190). */
	int q = (int)((p2 >> CN_PH_QUAD_SHIFT) & CN_PH_QUAD_MASK);
	cn_u64 f2 = p2 & CN_PH_FRAC_MASK, f1 = p1, f0 = p0;
	bool negative = false;
	if (f2 >> (CN_PH_QUAD_SHIFT - 1)) {		/* fraction >= 1/2: round up the quadrant */
		q = (q + 1) & CN_PH_QUAD_MASK;
		f2 = ~f2 & CN_PH_FRAC_MASK;		/* 1 - f, up to the last bit */
		f1 = ~f1;
		f0 = ~f0;
		negative = true;
	}
	cn_dd f = cn_dd_of(0.0);
	f = cn_ph_accumulate(f, f0, 190);
	f = cn_ph_accumulate(f, f1, 126);
	f = cn_ph_accumulate(f, f2, 62);
	cn_dd rr = cn_dd_mul(f, CN_DD_PI_2);
	*r = negative ? cn_dd_neg(rr) : rr;
	return q;
}

/* x = q pi/2 + r for any finite x. */
CN_INL int cn_trig_reduce(double x, cn_dd *r)
{
	double ax = __builtin_fabs(x);
	if (ax < CN_DD_PI_4.hi) {
		*r = cn_dd_of(x);
		return 0;
	}
	int q = cn_trig_reduce_large(ax, r);
	if (x < 0) {
		q = (CN_PH_QUAD_MASK + 1 - q) & CN_PH_QUAD_MASK;
		*r = cn_dd_neg(*r);
	}
	return q;
}
