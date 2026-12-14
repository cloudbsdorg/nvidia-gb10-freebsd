/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * int/bits.inc - integer and bit operations of libdevice (Track #2433, S4b),
 * from the CUDA Math API integer intrinsics and the PTX ISA (abs, min, max,
 * mul.hi, mul24, popc, clz, brev, prmt, sad, and the averages).  The
 * results of each are defined bit for bit, so the host test compares them to
 * a plain model with equality.
 */

enum { CN_BITS32 = 32, CN_BITS64 = 64, CN_BYTE_BITS = 8, CN_HALF32 = 16 };
/* mul24 keeps the low 24 bits of each operand (PTX mul24). */
enum { CN_MUL24_BITS = 24 };
/* prmt (PTX byte permute): selector nibble: bits 0-2 pick a byte of the 8 in
 * {b:a}, bit 3 replicates that byte's sign. */
enum { CN_PRMT_NIBBLE = 4, CN_PRMT_BYTE_MASK = 7, CN_PRMT_SIGN = 8, CN_PRMT_LANES = 4 };

CN_FN int __nv_abs(int a) { return a < 0 ? (int)(0u - (cn_u32)a) : a; }
CN_FN long long __nv_llabs(long long a) { return a < 0 ? (long long)(0ull - (cn_u64)a) : a; }
CN_FN int __nv_max(int a, int b) { return a > b ? a : b; }
CN_FN int __nv_min(int a, int b) { return a < b ? a : b; }
CN_FN unsigned int __nv_umax(unsigned int a, unsigned int b) { return a > b ? a : b; }
CN_FN unsigned int __nv_umin(unsigned int a, unsigned int b) { return a < b ? a : b; }
CN_FN long long __nv_llmax(long long a, long long b) { return a > b ? a : b; }
CN_FN long long __nv_llmin(long long a, long long b) { return a < b ? a : b; }
CN_FN unsigned long long __nv_ullmax(unsigned long long a, unsigned long long b) { return a > b ? a : b; }
CN_FN unsigned long long __nv_ullmin(unsigned long long a, unsigned long long b) { return a < b ? a : b; }

CN_FN int __nv_popc(unsigned int a) { return __builtin_popcount(a); }
CN_FN int __nv_popcll(unsigned long long a) { return __builtin_popcountll(a); }
/* clz of zero is the operand width (PTX clz). */
CN_FN int __nv_clz(int a) { return a ? __builtin_clz((cn_u32)a) : CN_BITS32; }
CN_FN int __nv_clzll(long long a) { return a ? __builtin_clzll((cn_u64)a) : CN_BITS64; }
/* ffs: one more than the index of the least significant set bit, 0 for 0. */
CN_FN int __nv_ffs(int a) { return a ? __builtin_ctz((cn_u32)a) + 1 : 0; }
CN_FN int __nv_ffsll(long long a) { return a ? __builtin_ctzll((cn_u64)a) + 1 : 0; }

/* brev: the bits in reverse order, by exchanging halves of doubling width. */
CN_FN int __nv_brev(int a)
{
	cn_u32 v = (cn_u32)a;
	v = ((v >> 1) & 0x55555555u) | ((v & 0x55555555u) << 1);
	v = ((v >> 2) & 0x33333333u) | ((v & 0x33333333u) << 2);
	v = ((v >> 4) & 0x0f0f0f0fu) | ((v & 0x0f0f0f0fu) << 4);
	v = ((v >> 8) & 0x00ff00ffu) | ((v & 0x00ff00ffu) << 8);
	return (int)((v >> CN_HALF32) | (v << CN_HALF32));
}
CN_FN long long __nv_brevll(long long a)
{
	cn_u64 v = (cn_u64)a;
	cn_u32 lo = (cn_u32)v, hi = (cn_u32)(v >> CN_BITS32);
	return (long long)(((cn_u64)(cn_u32)__nv_brev((int)lo) << CN_BITS32) |
	    (cn_u32)__nv_brev((int)hi));
}

/* byte_perm(x, y, s): each selector nibble of s picks a byte of {y:x}. */
CN_FN int __nv_byte_perm(int a, int b, int c)
{
	cn_u64 pool = ((cn_u64)(cn_u32)b << CN_BITS32) | (cn_u32)a;
	cn_u32 sel = (cn_u32)c, out = 0;
	for (int i = 0; i < CN_PRMT_LANES; i++) {
		cn_u32 nib = (sel >> (CN_PRMT_NIBBLE * i)) & 0xf;
		cn_u32 byte = (cn_u32)(pool >> (CN_BYTE_BITS * (nib & CN_PRMT_BYTE_MASK))) & 0xff;
		if (nib & CN_PRMT_SIGN)
			byte = (byte & 0x80) ? 0xff : 0;
		out |= byte << (CN_BYTE_BITS * i);
	}
	return (int)out;
}

CN_FN int __nv_mulhi(int a, int b) { return (int)(((long long)a * b) >> CN_BITS32); }
CN_FN unsigned int __nv_umulhi(unsigned int a, unsigned int b) { return (unsigned int)(((cn_u64)a * b) >> CN_BITS32); }
CN_FN int __nv_mul24(int a, int b)
{
	int x = (int)((cn_u32)a << (CN_BITS32 - CN_MUL24_BITS)) >> (CN_BITS32 - CN_MUL24_BITS);
	int y = (int)((cn_u32)b << (CN_BITS32 - CN_MUL24_BITS)) >> (CN_BITS32 - CN_MUL24_BITS);
	return (int)((cn_u32)x * (cn_u32)y);
}
CN_FN unsigned int __nv_umul24(unsigned int a, unsigned int b)
{
	enum { MASK = (1 << CN_MUL24_BITS) - 1 };
	return (a & MASK) * (b & MASK);
}

/* The high 64 bits of the 128-bit product, from 32-bit partial products. */
CN_FN unsigned long long __nv_umul64hi(unsigned long long a, unsigned long long b)
{
	cn_u64 al = (cn_u32)a, ah = a >> CN_BITS32, bl = (cn_u32)b, bh = b >> CN_BITS32;
	cn_u64 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	cn_u64 mid = (ll >> CN_BITS32) + (cn_u32)lh + (cn_u32)hl;
	return hh + (lh >> CN_BITS32) + (hl >> CN_BITS32) + (mid >> CN_BITS32);
}
CN_FN long long __nv_mul64hi(long long a, long long b)
{
	cn_u64 hi = __nv_umul64hi((cn_u64)a, (cn_u64)b);
	if (a < 0)
		hi -= (cn_u64)b;
	if (b < 0)
		hi -= (cn_u64)a;
	return (long long)hi;
}

/* hadd: floor of the mean without overflow; rhadd: rounded up. */
CN_FN int __nv_hadd(int a, int b) { return (int)(((long long)a + b) >> 1); }
CN_FN int __nv_rhadd(int a, int b) { return (int)(((long long)a + b + 1) >> 1); }
CN_FN int __nv_uhadd(unsigned int a, unsigned int b) { return (int)(((cn_u64)a + b) >> 1); }
CN_FN unsigned int __nv_urhadd(unsigned int a, unsigned int b) { return (unsigned int)(((cn_u64)a + b + 1) >> 1); }

/* sad(a, b, c) = |a - b| + c, signed and unsigned (PTX sad). */
CN_FN int __nv_sad(int a, int b, int c)
{
	long long d = (long long)a - b;
	return (int)((cn_u32)(d < 0 ? -d : d) + (cn_u32)c);
}
CN_FN unsigned int __nv_usad(unsigned int a, unsigned int b, unsigned int c)
{
	return (a > b ? a - b : b - a) + c;
}
