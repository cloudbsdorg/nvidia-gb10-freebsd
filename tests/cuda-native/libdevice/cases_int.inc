/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_int.inc - the integer, bit and SIMD cases of the libdevice suite.
 * The models are written lane by lane over arrays, independently of the
 * template code under test.
 */

using namespace ld;

static int model_popc(uint64_t v) { int n = 0; while (v) { n += (int)(v & 1); v >>= 1; } return n; }
static int model_clz(uint64_t v, int w) { int n = 0; for (int i = w - 1; i >= 0 && !((v >> i) & 1); i--) n++; return n; }
static int model_ffs(uint64_t v, int w) { for (int i = 0; i < w; i++) if ((v >> i) & 1) return i + 1; return 0; }
static uint64_t model_brev(uint64_t v, int w) { uint64_t r = 0; for (int i = 0; i < w; i++) if ((v >> i) & 1) r |= 1ULL << (w - 1 - i); return r; }

/* lanes: width w bits, count 32/w */
static int64_t lane_s(uint32_t v, int w, int i) { uint32_t m = (1u << w) - 1; int64_t x = (v >> (w * i)) & m; return (x & (1u << (w - 1))) ? x - (int64_t)(1u << w) : x; }
static int64_t lane_u(uint32_t v, int w, int i) { return (v >> (w * i)) & ((1u << w) - 1); }
static int64_t clampv(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : v > hi ? hi : v; }

enum { M_ADD, M_ADDSS, M_ADDUS, M_SUB, M_SUBSS, M_SUBUS, M_AVGS, M_AVGU, M_HADDU, M_MAXS, M_MAXU, M_MINS, M_MINU, M_ADS, M_ADU };
static int model_bin(int kind, int w, int a, int b)
{
	uint32_t r = 0, m = (1u << w) - 1;
	int64_t smin = -(1LL << (w - 1)), smax = (1LL << (w - 1)) - 1;
	for (int i = 0; i < 32 / w; i++) {
		int64_t sa = lane_s(a, w, i), sb = lane_s(b, w, i), ua = lane_u(a, w, i), ub = lane_u(b, w, i), v = 0;
		switch (kind) {
		case M_ADD: v = ua + ub; break;
		case M_ADDSS: v = clampv(sa + sb, smin, smax); break;
		case M_ADDUS: v = clampv(ua + ub, 0, m); break;
		case M_SUB: v = ua - ub; break;
		case M_SUBSS: v = clampv(sa - sb, smin, smax); break;
		case M_SUBUS: v = clampv(ua - ub, 0, m); break;
		case M_AVGS: v = (sa + sb + 1) >> 1; break;
		case M_AVGU: v = (ua + ub + 1) >> 1; break;
		case M_HADDU: v = (ua + ub) >> 1; break;
		case M_MAXS: v = sa > sb ? sa : sb; break;
		case M_MAXU: v = ua > ub ? ua : ub; break;
		case M_MINS: v = sa < sb ? sa : sb; break;
		case M_MINU: v = ua < ub ? ua : ub; break;
		case M_ADS: v = sa > sb ? sa - sb : sb - sa; break;
		case M_ADU: v = ua > ub ? ua - ub : ub - ua; break;
		}
		r |= ((uint32_t)v & m) << (w * i);
	}
	return (int)r;
}
enum { U_ABS, U_ABSSS, U_NEG, U_NEGSS };
static int model_un(int kind, int w, int a)
{
	uint32_t r = 0, m = (1u << w) - 1;
	int64_t smin = -(1LL << (w - 1)), smax = (1LL << (w - 1)) - 1;
	for (int i = 0; i < 32 / w; i++) {
		int64_t s = lane_s(a, w, i), v = 0;
		switch (kind) {
		case U_ABS: v = s < 0 ? -s : s; break;
		case U_ABSSS: v = clampv(s < 0 ? -s : s, smin, smax); break;
		case U_NEG: v = -s; break;
		case U_NEGSS: v = clampv(-s, smin, smax); break;
		}
		r |= ((uint32_t)v & m) << (w * i);
	}
	return (int)r;
}
enum { C_EQ, C_NE, C_GES, C_GEU, C_GTS, C_GTU, C_LES, C_LEU, C_LTS, C_LTU };
static int model_cmp(int kind, int w, int a, int b, bool mask)
{
	uint32_t r = 0, m = (1u << w) - 1;
	for (int i = 0; i < 32 / w; i++) {
		int64_t sa = lane_s(a, w, i), sb = lane_s(b, w, i), ua = lane_u(a, w, i), ub = lane_u(b, w, i);
		bool t = false;
		switch (kind) {
		case C_EQ: t = ua == ub; break;
		case C_NE: t = ua != ub; break;
		case C_GES: t = sa >= sb; break;
		case C_GEU: t = ua >= ub; break;
		case C_GTS: t = sa > sb; break;
		case C_GTU: t = ua > ub; break;
		case C_LES: t = sa <= sb; break;
		case C_LEU: t = ua <= ub; break;
		case C_LTS: t = sa < sb; break;
		case C_LTU: t = ua < ub; break;
		}
		if (t) r |= (mask ? m : 1u) << (w * i);
	}
	return (int)r;
}
static int model_sad(int w, int a, int b, bool sgn)
{
	int64_t sum = 0;
	for (int i = 0; i < 32 / w; i++) {
		int64_t x = sgn ? lane_s(a, w, i) : lane_u(a, w, i), y = sgn ? lane_s(b, w, i) : lane_u(b, w, i);
		sum += x > y ? x - y : y - x;
	}
	return (int)sum;
}

#define E_BIN(N, K) \
	exact2<int>("__nv_v" #N "2", __nv_v##N##2, [](int a, int b) { return model_bin(K, 16, a, b); }); \
	exact2<int>("__nv_v" #N "4", __nv_v##N##4, [](int a, int b) { return model_bin(K, 8, a, b); });
#define E_UN(N, K) \
	exact1<int>("__nv_v" #N "2", __nv_v##N##2, [](int a) { return model_un(K, 16, a); }); \
	exact1<int>("__nv_v" #N "4", __nv_v##N##4, [](int a) { return model_un(K, 8, a); });
#define E_CMP(N, K) \
	exact2<int>("__nv_vcmp" #N "2", __nv_vcmp##N##2, [](int a, int b) { return model_cmp(K, 16, a, b, true); }); \
	exact2<int>("__nv_vcmp" #N "4", __nv_vcmp##N##4, [](int a, int b) { return model_cmp(K, 8, a, b, true); }); \
	exact2<int>("__nv_vset" #N "2", __nv_vset##N##2, [](int a, int b) { return model_cmp(K, 16, a, b, false); }); \
	exact2<int>("__nv_vset" #N "4", __nv_vset##N##4, [](int a, int b) { return model_cmp(K, 8, a, b, false); });

/* Known answers worked by hand from the documented behaviour, so the models
 * above are not the only reading of it. */
struct Kat {
	const char *name;
	int got, want;
};
static void run_int_known_answers()
{
	const Kat kats[] = {
		{"vaddss2 saturates high", __nv_vaddss2(0x7fff0001, 0x00010001), 0x7fff0002},
		{"vaddus2 saturates high", __nv_vaddus2(0xffff0001, 0x00010001), (int)0xffff0002},
		{"vsubus2 saturates at zero", __nv_vsubus2(0x00010005, 0x00020003), 0x00000002},
		{"vabs2 wraps -32768", __nv_vabs2((int)0x8000fffe), (int)0x80000002},
		{"vabsss2 saturates -32768", __nv_vabsss2((int)0x8000fffe), 0x7fff0002},
		{"vnegss4 saturates -128", __nv_vnegss4((int)0x80ff0102), 0x7f01fffe},
		{"vcmpeq2 mask", __nv_vcmpeq2(0x00010002, 0x00010003), (int)0xffff0000},
		{"vseteq2 one", __nv_vseteq2(0x00010002, 0x00010003), 0x00010000},
		{"vcmpgts2 signed", __nv_vcmpgts2(0x00007fff, (int)0x0000ffff), 0x0000ffff},
		{"vavgu4 rounds up", __nv_vavgu4(0x01020304, 0x02030405), 0x02030405},
		{"vhaddu4 truncates", __nv_vhaddu4(0x01020304, 0x02030405), 0x01020304},
		{"vsadu4 sum", __nv_vsadu4(0x0a141e28, 0x0a0a0a0a), 0 + 10 + 20 + 30},
		{"byte_perm identity", __nv_byte_perm(0x03020100, 0x07060504, 0x3210), 0x03020100},
		{"byte_perm sign replicate", __nv_byte_perm((int)0x00000080, 0, 0x0008), (int)0x808080ff},
		{"brev 1", __nv_brev(1), (int)0x80000000},
		{"clz 0", __nv_clz(0), 32},
		{"mul24 negative", __nv_mul24(-2, 3), -6},
		{"mulhi 2^30*4", __nv_mulhi(0x40000000, 4), 1},
	};
	for (const Kat &k : kats)
		row_exact(k.name, k.got != k.want);
}

static void run_int()
{
	run_int_known_answers();
	exact1<int>("__nv_abs", __nv_abs, [](int a) { return (int)(a < 0 ? 0u - (uint32_t)a : (uint32_t)a); });
	exact1<long long>("__nv_llabs", __nv_llabs, [](long long a) { return (long long)(a < 0 ? 0ull - (uint64_t)a : (uint64_t)a); });
	exact2<int>("__nv_max", __nv_max, [](int a, int b) { return a >= b ? a : b; });
	exact2<int>("__nv_min", __nv_min, [](int a, int b) { return a <= b ? a : b; });
	exact2<unsigned>("__nv_umax", __nv_umax, [](unsigned a, unsigned b) { return a >= b ? a : b; });
	exact2<unsigned>("__nv_umin", __nv_umin, [](unsigned a, unsigned b) { return a <= b ? a : b; });
	exact2<long long>("__nv_llmax", __nv_llmax, [](long long a, long long b) { return a >= b ? a : b; });
	exact2<long long>("__nv_llmin", __nv_llmin, [](long long a, long long b) { return a <= b ? a : b; });
	exact2<unsigned long long>("__nv_ullmax", __nv_ullmax, [](unsigned long long a, unsigned long long b) { return a >= b ? a : b; });
	exact2<unsigned long long>("__nv_ullmin", __nv_ullmin, [](unsigned long long a, unsigned long long b) { return a <= b ? a : b; });
	exact1<unsigned>("__nv_popc", __nv_popc, [](unsigned a) { return model_popc(a); });
	exact1<unsigned long long>("__nv_popcll", __nv_popcll, [](unsigned long long a) { return model_popc(a); });
	exact1<int>("__nv_clz", __nv_clz, [](int a) { return model_clz((uint32_t)a, 32); });
	exact1<long long>("__nv_clzll", __nv_clzll, [](long long a) { return model_clz((uint64_t)a, 64); });
	exact1<int>("__nv_ffs", __nv_ffs, [](int a) { return model_ffs((uint32_t)a, 32); });
	exact1<long long>("__nv_ffsll", __nv_ffsll, [](long long a) { return model_ffs((uint64_t)a, 64); });
	exact1<int>("__nv_brev", __nv_brev, [](int a) { return (int)model_brev((uint32_t)a, 32); });
	exact1<long long>("__nv_brevll", __nv_brevll, [](long long a) { return (long long)model_brev((uint64_t)a, 64); });
	exact3<int>("__nv_byte_perm", __nv_byte_perm, [](int a, int b, int c) {
		uint8_t pool[8];
		for (int i = 0; i < 4; i++) { pool[i] = (uint8_t)((uint32_t)a >> (8 * i)); pool[4 + i] = (uint8_t)((uint32_t)b >> (8 * i)); }
		uint32_t out = 0;
		for (int i = 0; i < 4; i++) {
			int nib = ((uint32_t)c >> (4 * i)) & 0xf;
			uint8_t v = pool[nib & 7];
			if (nib & 8) v = (v & 0x80) ? 0xff : 0x00;
			out |= (uint32_t)v << (8 * i);
		}
		return (int)out; });
	exact2<int>("__nv_mulhi", __nv_mulhi, [](int a, int b) { return (int)(((int64_t)a * (int64_t)b) >> 32); });
	exact2<unsigned>("__nv_umulhi", __nv_umulhi, [](unsigned a, unsigned b) { return (unsigned)(((uint64_t)a * b) >> 32); });
	exact2<int>("__nv_mul24", __nv_mul24, [](int a, int b) {
		int64_t x = (int64_t)((int32_t)((uint32_t)a << 8) >> 8), y = (int64_t)((int32_t)((uint32_t)b << 8) >> 8);
		return (int)(uint32_t)(x * y); });
	exact2<unsigned>("__nv_umul24", __nv_umul24, [](unsigned a, unsigned b) { return (unsigned)((uint64_t)(a & 0xffffff) * (b & 0xffffff)); });
	exact2<unsigned long long>("__nv_umul64hi", __nv_umul64hi, [](unsigned long long a, unsigned long long b) { return (unsigned long long)(((unsigned __int128)a * b) >> 64); });
	exact2<long long>("__nv_mul64hi", __nv_mul64hi, [](long long a, long long b) { return (long long)(((__int128)a * b) >> 64); });
	exact2<int>("__nv_hadd", __nv_hadd, [](int a, int b) { return (int)(((int64_t)a + b) >> 1); });
	exact2<int>("__nv_rhadd", __nv_rhadd, [](int a, int b) { return (int)(((int64_t)a + b + 1) >> 1); });
	exact2<unsigned>("__nv_uhadd", __nv_uhadd, [](unsigned a, unsigned b) { return (int)(((uint64_t)a + b) >> 1); });
	exact2<unsigned>("__nv_urhadd", __nv_urhadd, [](unsigned a, unsigned b) { return (unsigned)(((uint64_t)a + b + 1) >> 1); });
	exact3<int>("__nv_sad", __nv_sad, [](int a, int b, int c) { int64_t d = (int64_t)a - b; return (int)(uint32_t)((d < 0 ? -d : d) + c); });
	exact3<unsigned>("__nv_usad", __nv_usad, [](unsigned a, unsigned b, unsigned c) { return (unsigned)((a > b ? a - b : b - a) + c); });

	E_BIN(add, M_ADD) E_BIN(addss, M_ADDSS) E_BIN(addus, M_ADDUS)
	E_BIN(sub, M_SUB) E_BIN(subss, M_SUBSS) E_BIN(subus, M_SUBUS)
	E_BIN(avgs, M_AVGS) E_BIN(avgu, M_AVGU) E_BIN(haddu, M_HADDU)
	E_BIN(maxs, M_MAXS) E_BIN(maxu, M_MAXU) E_BIN(mins, M_MINS) E_BIN(minu, M_MINU)
	E_BIN(absdiffs, M_ADS) E_BIN(absdiffu, M_ADU)
	E_UN(abs, U_ABS) E_UN(absss, U_ABSSS) E_UN(neg, U_NEG) E_UN(negss, U_NEGSS)
	E_CMP(eq, C_EQ) E_CMP(ne, C_NE) E_CMP(ges, C_GES) E_CMP(geu, C_GEU) E_CMP(gts, C_GTS)
	E_CMP(gtu, C_GTU) E_CMP(les, C_LES) E_CMP(leu, C_LEU) E_CMP(lts, C_LTS) E_CMP(ltu, C_LTU)
	exact2<int>("__nv_vsads2", __nv_vsads2, [](int a, int b) { return model_sad(16, a, b, true); });
	exact2<int>("__nv_vsads4", __nv_vsads4, [](int a, int b) { return model_sad(8, a, b, true); });
	exact2<int>("__nv_vsadu2", __nv_vsadu2, [](int a, int b) { return model_sad(16, a, b, false); });
	exact2<int>("__nv_vsadu4", __nv_vsadu4, [](int a, int b) { return model_sad(8, a, b, false); });
}
