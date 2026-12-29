/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * int/simd.h - the SIMD-in-a-word intrinsics of libdevice: 2 x 16-bit and 4 x 8-bit lanes of a 32-bit word, from the CUDA Math
 * API (SIMD Intrinsics) and the PTX ISA video instructions.  One template
 * per shape of operation, instantiated per lane width; the entries below
 * name the lane width in the suffix (2 or 4) as the API does.
 *
 * Result forms: a "vcmp" compare writes an all-ones lane for true, a "vset"
 * compare writes 1; "ss" saturates signed, "us" saturates unsigned; the
 * average "vavg" rounds up and "vhadd" truncates.
 */

enum { CN_LANE16 = 16, CN_LANE8 = 8 };

/* Lane access for a lane width W (16 or 8), signed or unsigned. */
template <int W> struct cn_lane {
	enum { COUNT = 32 / W };
	static const cn_u32 MASK = W == 32 ? 0xffffffffu : ((1u << W) - 1u);
	static CN_DEV __attribute__((always_inline)) cn_u32 get(cn_u32 w, int i) { return (w >> (W * i)) & MASK; }
	static CN_DEV __attribute__((always_inline)) int gets(cn_u32 w, int i)
	{
		cn_u32 v = get(w, i);
		return (int)(v ^ (1u << (W - 1))) - (int)(1u << (W - 1));
	}
	static CN_DEV __attribute__((always_inline)) cn_u32 put(cn_u32 r, int i, int v) { return r | (((cn_u32)v & MASK) << (W * i)); }
	static CN_DEV __attribute__((always_inline)) int smax() { return (int)(1u << (W - 1)) - 1; }
	static CN_DEV __attribute__((always_inline)) int smin() { return -(int)(1u << (W - 1)); }
};

CN_INL int cn_sat_s(long long v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : (int)v; }
CN_INL int cn_sat_u(long long v, int hi) { return v < 0 ? 0 : v > hi ? hi : (int)v; }

enum cn_simd2op {
	CN_OP_ADD, CN_OP_ADDSS, CN_OP_ADDUS, CN_OP_SUB, CN_OP_SUBSS, CN_OP_SUBUS,
	CN_OP_AVGS, CN_OP_AVGU, CN_OP_HADDU, CN_OP_MAXS, CN_OP_MAXU, CN_OP_MINS,
	CN_OP_MINU, CN_OP_ABSDIFFS, CN_OP_ABSDIFFU
};
enum cn_simd1op { CN_OP_ABS, CN_OP_ABSSS, CN_OP_NEG, CN_OP_NEGSS };
enum cn_cmpop { CN_CMP_EQ, CN_CMP_NE, CN_CMP_GES, CN_CMP_GEU, CN_CMP_GTS, CN_CMP_GTU,
    CN_CMP_LES, CN_CMP_LEU, CN_CMP_LTS, CN_CMP_LTU };

/* The sums, the differences and the averages of one lane. */
template <int W> CN_INL long long cn_simd_arith(cn_simd2op op, cn_u32 a, cn_u32 b, int i)
{
	typedef cn_lane<W> L;
	long long us = L::get(a, i), vs = L::get(b, i);
	long long s = L::gets(a, i), t = L::gets(b, i);
	switch (op) {
	case CN_OP_ADD: return us + vs;
	case CN_OP_ADDSS: return cn_sat_s(s + t, L::smin(), L::smax());
	case CN_OP_ADDUS: return cn_sat_u(us + vs, (int)L::MASK);
	case CN_OP_SUB: return us - vs;
	case CN_OP_SUBSS: return cn_sat_s(s - t, L::smin(), L::smax());
	case CN_OP_SUBUS: return cn_sat_u(us - vs, (int)L::MASK);
	case CN_OP_AVGS: return (s + t + 1) >> 1;
	case CN_OP_AVGU: return (us + vs + 1) >> 1;
	default: return (us + vs) >> 1;			/* CN_OP_HADDU */
	}
}

/* The maxima, the minima and the absolute differences of one lane. */
template <int W> CN_INL long long cn_simd_order(cn_simd2op op, cn_u32 a, cn_u32 b, int i)
{
	typedef cn_lane<W> L;
	long long us = L::get(a, i), vs = L::get(b, i);
	long long s = L::gets(a, i), t = L::gets(b, i);
	switch (op) {
	case CN_OP_MAXS: return s > t ? s : t;
	case CN_OP_MAXU: return us > vs ? us : vs;
	case CN_OP_MINS: return s < t ? s : t;
	case CN_OP_MINU: return us < vs ? us : vs;
	case CN_OP_ABSDIFFS: return s > t ? s - t : t - s;
	default: return us > vs ? us - vs : vs - us;	/* CN_OP_ABSDIFFU */
	}
}

template <int W> CN_INL int cn_simd_bin(cn_simd2op op, int xa, int xb)
{
	typedef cn_lane<W> L;
	cn_u32 a = (cn_u32)xa, b = (cn_u32)xb, r = 0;
	for (int i = 0; i < L::COUNT; i++) {
		long long v = op < CN_OP_MAXS ? cn_simd_arith<W>(op, a, b, i) :
		    cn_simd_order<W>(op, a, b, i);
		r = L::put(r, i, (int)v);
	}
	return (int)r;
}

template <int W> CN_INL int cn_simd_un(cn_simd1op op, int xa)
{
	typedef cn_lane<W> L;
	cn_u32 a = (cn_u32)xa, r = 0;
	for (int i = 0; i < L::COUNT; i++) {
		long long s = L::gets(a, i), v = 0;
		switch (op) {
		case CN_OP_ABS: v = s < 0 ? -s : s; break;
		case CN_OP_ABSSS: v = cn_sat_s(s < 0 ? -s : s, L::smin(), L::smax()); break;
		case CN_OP_NEG: v = -s; break;
		case CN_OP_NEGSS: v = cn_sat_s(-s, L::smin(), L::smax()); break;
		}
		r = L::put(r, i, (int)v);
	}
	return (int)r;
}

/* mask: a true lane is all ones (vcmp) when set, 1 (vset) when clear. */
template <int W> CN_INL int cn_simd_cmp(cn_cmpop op, int xa, int xb, bool mask)
{
	typedef cn_lane<W> L;
	cn_u32 a = (cn_u32)xa, b = (cn_u32)xb, r = 0;
	for (int i = 0; i < L::COUNT; i++) {
		cn_u32 us = L::get(a, i), vs = L::get(b, i);
		int s = L::gets(a, i), t = L::gets(b, i);
		bool v = false;
		switch (op) {
		case CN_CMP_EQ: v = us == vs; break;
		case CN_CMP_NE: v = us != vs; break;
		case CN_CMP_GES: v = s >= t; break;
		case CN_CMP_GEU: v = us >= vs; break;
		case CN_CMP_GTS: v = s > t; break;
		case CN_CMP_GTU: v = us > vs; break;
		case CN_CMP_LES: v = s <= t; break;
		case CN_CMP_LEU: v = us <= vs; break;
		case CN_CMP_LTS: v = s < t; break;
		case CN_CMP_LTU: v = us < vs; break;
		}
		r = L::put(r, i, v ? (mask ? (int)L::MASK : 1) : 0);
	}
	return (int)r;
}

/* vsads/vsadu: the sum over the lanes of |a - b|, one scalar result. */
template <int W> CN_INL int cn_simd_sad(int xa, int xb, bool sign)
{
	typedef cn_lane<W> L;
	cn_u32 a = (cn_u32)xa, b = (cn_u32)xb, sum = 0;
	for (int i = 0; i < L::COUNT; i++) {
		long long x = sign ? L::gets(a, i) : (long long)L::get(a, i);
		long long y = sign ? L::gets(b, i) : (long long)L::get(b, i);
		sum += (cn_u32)(x > y ? x - y : y - x);
	}
	return (int)sum;
}

#define CN_SIMD_BIN(NAME, OP) \
	CN_FN int __nv_v##NAME##2(int a, int b) { return cn_simd_bin<CN_LANE16>(OP, a, b); } \
	CN_FN int __nv_v##NAME##4(int a, int b) { return cn_simd_bin<CN_LANE8>(OP, a, b); }
#define CN_SIMD_UN(NAME, OP) \
	CN_FN int __nv_v##NAME##2(int a) { return cn_simd_un<CN_LANE16>(OP, a); } \
	CN_FN int __nv_v##NAME##4(int a) { return cn_simd_un<CN_LANE8>(OP, a); }
#define CN_SIMD_CMP(NAME, OP) \
	CN_FN int __nv_vcmp##NAME##2(int a, int b) { return cn_simd_cmp<CN_LANE16>(OP, a, b, true); } \
	CN_FN int __nv_vcmp##NAME##4(int a, int b) { return cn_simd_cmp<CN_LANE8>(OP, a, b, true); } \
	CN_FN int __nv_vset##NAME##2(int a, int b) { return cn_simd_cmp<CN_LANE16>(OP, a, b, false); } \
	CN_FN int __nv_vset##NAME##4(int a, int b) { return cn_simd_cmp<CN_LANE8>(OP, a, b, false); }

CN_SIMD_BIN(add, CN_OP_ADD)
CN_SIMD_BIN(addss, CN_OP_ADDSS)
CN_SIMD_BIN(addus, CN_OP_ADDUS)
CN_SIMD_BIN(sub, CN_OP_SUB)
CN_SIMD_BIN(subss, CN_OP_SUBSS)
CN_SIMD_BIN(subus, CN_OP_SUBUS)
CN_SIMD_BIN(avgs, CN_OP_AVGS)
CN_SIMD_BIN(avgu, CN_OP_AVGU)
CN_SIMD_BIN(haddu, CN_OP_HADDU)
CN_SIMD_BIN(maxs, CN_OP_MAXS)
CN_SIMD_BIN(maxu, CN_OP_MAXU)
CN_SIMD_BIN(mins, CN_OP_MINS)
CN_SIMD_BIN(minu, CN_OP_MINU)
CN_SIMD_BIN(absdiffs, CN_OP_ABSDIFFS)
CN_SIMD_BIN(absdiffu, CN_OP_ABSDIFFU)
/* The sums of absolute differences. */
CN_FN int __nv_vsads2(int a, int b) { return cn_simd_sad<CN_LANE16>(a, b, true); }
CN_FN int __nv_vsads4(int a, int b) { return cn_simd_sad<CN_LANE8>(a, b, true); }
CN_FN int __nv_vsadu2(int a, int b) { return cn_simd_sad<CN_LANE16>(a, b, false); }
CN_FN int __nv_vsadu4(int a, int b) { return cn_simd_sad<CN_LANE8>(a, b, false); }

CN_SIMD_UN(abs, CN_OP_ABS)
CN_SIMD_UN(absss, CN_OP_ABSSS)
CN_SIMD_UN(neg, CN_OP_NEG)
CN_SIMD_UN(negss, CN_OP_NEGSS)
CN_SIMD_CMP(eq, CN_CMP_EQ)
CN_SIMD_CMP(ne, CN_CMP_NE)
CN_SIMD_CMP(ges, CN_CMP_GES)
CN_SIMD_CMP(geu, CN_CMP_GEU)
CN_SIMD_CMP(gts, CN_CMP_GTS)
CN_SIMD_CMP(gtu, CN_CMP_GTU)
CN_SIMD_CMP(les, CN_CMP_LES)
CN_SIMD_CMP(leu, CN_CMP_LEU)
CN_SIMD_CMP(lts, CN_CMP_LTS)
CN_SIMD_CMP(ltu, CN_CMP_LTU)
