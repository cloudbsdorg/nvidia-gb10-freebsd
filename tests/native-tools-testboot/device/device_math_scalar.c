/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * device_math_scalar.c - the scalar, warp and block forms of PTX that no
 * program of the kit checked on a card: mad, div, bfe, dp4a, selp, bar.sync,
 * membar and fence, red, vote, redux, vsub4, vset4, trap and brkpt.  Each
 * exercise runs one block of 64 threads, every thread with its own inputs
 * a, b and c (words of a deterministic table that holds the edge values),
 * and compares every word the kernel writes with a host reference written
 * from the PTX manual.  The names are scalar_NAME; `device_math scalar_NAME
 * --ptx` prints the program without a card and `device_math scalar_selftest`
 * checks the references against numbers worked out by hand.
 */
#include <cuda.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

#include "device_math.h"

enum {
	THREADS = 64,
	WARP = 32,
	ARRAYS = 8,		/* a, b, c in; d, e, f out; two spare */
	SPARE_WORDS = 16,	/* scratch of the exercises that need memory */
	WORDS = ARRAYS * THREADS + SPARE_WORDS,
	PTX_BYTES = 4096,
	IN_A = 0, IN_B = THREADS, IN_C = 2 * THREADS,
	OUT_D = 3 * THREADS, OUT_E = 4 * THREADS, OUT_F = 5 * THREADS,
	SCRATCH = ARRAYS * THREADS,
	WORD_BYTES = 4,
	SPIN_LIMIT = 20000000,
	POISON = 0xdead0000u,
};

typedef void (*reference)(const uint32_t *in, uint32_t *expect);

struct scalar_case {
	const char *name;
	const char *code;	/* statements; see the registers in kernel_text */
	reference ref;
	int must_fail;		/* the launch must not complete (trap, brkpt) */
	CUresult must_end_with;	/* the error the synchronization must give when must_fail: see trap_verdict */
};

/* ---- the inputs -------------------------------------------------------- */

static uint32_t
next_random(uint32_t *state)
{
	*state ^= *state << 13;
	*state ^= *state >> 17;
	*state ^= *state << 5;
	return (*state);
}

/* Edge values first, then pseudo random words from a fixed seed. */
static void
make_inputs(uint32_t *in)
{
	static const uint32_t edges[] = { 0, 1, 2, 0x7f, 0x80, 0xff, 0x100,
	    0x7fffffffu, 0x80000000u, 0x80000001u, 0xffffffffu, 0xfffffffeu,
	    0x01020304u, 0xfffefdfcu, 0x80ff7f01u, 0x7f80017fu };
	uint32_t state = 0x2545f491u;
	unsigned i;

	for (i = 0; i < ARRAYS * THREADS; i++)
		in[i] = next_random(&state);
	for (i = 0; i < THREADS; i++) {
		in[IN_A + i] = i < sizeof(edges) / sizeof(*edges) ?
		    edges[i] : in[IN_A + i];
		in[IN_B + i] = (i + 5) < sizeof(edges) / sizeof(*edges) ?
		    edges[i + 5] : in[IN_B + i];
	}
	for (i = 0; i < SPARE_WORDS; i++)
		in[SCRATCH + i] = 0;
}


/* ---- the references (PTX manual of the instruction, section named) ------- */

static uint32_t
byte_of(uint32_t w, unsigned i)
{
	return ((w >> (8 * i)) & 0xffu);
}

static int32_t
sbyte_of(uint32_t w, unsigned i)
{
	return ((int8_t)byte_of(w, i));
}

/* 9.7.1.5 mad.lo.s32: the low 32 bits of a * b + c. */
static void
ref_mad(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++)
		x[OUT_D + i] = (uint32_t)((uint64_t)in[IN_A + i] * in[IN_B + i] +
		    in[IN_C + i]);
}

/* The divisor of a lane: never zero, never -1 with INT_MIN (undefined). */
static uint32_t
divisor(const uint32_t *in, unsigned i)
{
	uint32_t b = in[IN_B + i];

	if (b == 0 || b == 0xffffffffu)
		b = 3;
	return (b);
}

/* 9.7.1.8 div.s32, div.u32: the quotient truncated toward zero. */

static float
as_float(uint32_t w)
{
	float f;

	memcpy(&f, &w, sizeof(f));
	return (f);
}

static uint32_t
float_bits(float f)
{
	uint32_t w;

	memcpy(&w, &f, sizeof(w));
	return (w);
}

/* 9.7.3 div.rn.f32 on inputs that are normal numbers: IEEE division. */
static uint32_t
finite_input(uint32_t w, unsigned i)
{
	return (0x3f800000u | (w & 0x007fffffu) | ((i & 7u) << 23));
}

/* d and e: the integer quotients; f: div.rn.f32 of two normal numbers. */
static void
ref_div(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i], b = divisor(in, i);

		x[OUT_D + i] = (uint32_t)((int32_t)a / (int32_t)b);
		x[OUT_E + i] = a / b;
		x[OUT_F + i] = float_bits(as_float(finite_input(in[IN_A + i], i)) /
		    as_float(finite_input(in[IN_B + i], i + 3)));
	}
}

/* 9.7.1.20 bfe: the pseudo code of the manual, bit by bit.  The compiler takes
 * constant position and length that stay inside the register: three pairs, one
 * per result array. */
static uint64_t
bfe_ref(uint64_t a, uint32_t b, uint32_t c, int is_signed, unsigned msb)
{
	unsigned pos = b & 0xff, len = c & 0xff, sbit, i;
	uint64_t d = 0;

	if (!is_signed || len == 0)
		sbit = 0;
	else {
		unsigned top = pos + len - 1 < msb ? pos + len - 1 : msb;

		sbit = (a >> top) & 1;
	}
	for (i = 0; i <= msb; i++) {
		unsigned bit = (i < len && pos + i <= msb) ? (a >> (pos + i)) & 1 : sbit;

		d |= (uint64_t)bit << i;
	}
	return (d);
}

static void
ref_bfe(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i];

		x[OUT_D + i] = (uint32_t)bfe_ref(a, 4, 8, 0, 31);
		x[OUT_E + i] = (uint32_t)bfe_ref(a, 4, 8, 1, 31);
		x[OUT_F + i] = (uint32_t)bfe_ref(a, 16, 16, 1, 31);
	}
}

/* 9.7.1.24 dp4a: c plus the four byte products, unsigned and signed. */
static void
ref_dp4a(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i], b = in[IN_B + i], c = in[IN_C + i];
		uint32_t u = c;
		uint32_t s = c;	/* the sum wraps modulo 2^32 as the PTX says */

		for (unsigned k = 0; k < 4; k++) {
			u += byte_of(a, k) * byte_of(b, k);
			s += (uint32_t)(sbyte_of(a, k) * sbyte_of(b, k));
		}
		x[OUT_D + i] = u;
		x[OUT_E + i] = s;
	}
}

/* 9.7.6 selp: a when the predicate is true, else b; the predicate is the low bit of c. */
static void
ref_selp(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++)
		x[OUT_D + i] = (in[IN_C + i] & 1) ? in[IN_A + i] : in[IN_B + i];
}

/* 9.7.11 bar.sync: after the barrier a thread reads what the thread of the
 * other warp wrote before it. */
static void
ref_barrier(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++)
		x[OUT_D + i] = in[IN_A + (i + WARP) % THREADS];
}

/*
 * 9.7.11 membar and fence: the consumer in the second warp sees the data the producer in the first warp wrote before its fences and its
 * flag.  The two words of the exercise are named once, in bytes from %scr as the PTX addresses them, and the reference reads the same
 * names: the data at byte MEMBAR_DATA_BYTE (word 0), the flag at byte MEMBAR_FLAG_BYTE (word 1: the ptx address %scr+4 is a byte offset).
 * The flag word starts at zero (make_inputs clears the spare words; scratch_init sets only the words of red) and the producer alone
 * writes it, so a consumer that has seen the flag has seen a store of the producer; the selftest holds both facts.
 */
#define MEMBAR_DATA_BYTE 0
#define MEMBAR_FLAG_BYTE 4
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define MEMBAR_DATA_ADDR "[%scr+" STRINGIFY(MEMBAR_DATA_BYTE) "]"
#define MEMBAR_FLAG_ADDR "[%scr+" STRINGIFY(MEMBAR_FLAG_BYTE) "]"
#define MEMBAR_DATA_WORD (SCRATCH + MEMBAR_DATA_BYTE / WORD_BYTES)
#define MEMBAR_FLAG_WORD (SCRATCH + MEMBAR_FLAG_BYTE / WORD_BYTES)
#define MEMBAR_FLAG_UP 1u

static void
ref_membar(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++)
		x[OUT_D + i] = in[IN_A + i];
	x[OUT_D + WARP] = in[IN_A] ^ 0x5a5a5a5au;
	x[MEMBAR_DATA_WORD] = in[IN_A] ^ 0x5a5a5a5au;
	x[MEMBAR_FLAG_WORD] = MEMBAR_FLAG_UP;
}

/* The control: the producer publishes the data and never raises the flag.  The consumer must then wait out its spin and report the
 * poison, which shows the consumer waits for the flag and does not pass on whatever the memory holds. */
static void
ref_membar_noflag(const uint32_t *in, uint32_t *x)
{
	ref_membar(in, x);
	x[OUT_D + WARP] = POISON;
	x[MEMBAR_FLAG_WORD] = 0;
}

/* 9.7.11 red: add, max, or, min and and into five words, all 64 threads. */
static void
ref_red(const uint32_t *in, uint32_t *x)
{
	uint32_t sum = 0, max = 0, or = 0, min = 0xffffffffu, and = 0xffffffffu;

	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i];

		sum += a;
		if (a > max)
			max = a;
		or |= a;
		if (a < min)
			min = a;
		and &= a;
	}
	/* the words start at the values below: 0, 0, 0, all ones, all ones */
	x[SCRATCH] = sum;
	x[SCRATCH + 1] = max;
	x[SCRATCH + 2] = or;
	x[SCRATCH + 3] = min;
	x[SCRATCH + 4] = and;
}

/* The predicate of the vote exercises: the low two bits of a, true when set. */
static unsigned
vote_pred(const uint32_t *in, unsigned i)
{
	unsigned warp = i / WARP;

	/* warp 0: mixed, warp 1: all lanes true */
	return (warp == 1 ? 1 : (in[IN_A + i] & 3) != 0);
}

/* 9.7.13 vote.sync: ballot of the lanes, and all, any and uni of the warp. */
static void
ref_vote(const uint32_t *in, uint32_t *x)
{
	for (unsigned w = 0; w < THREADS / WARP; w++) {
		uint32_t ballot = 0;
		unsigned all = 1, any = 0, i;

		for (i = 0; i < WARP; i++) {
			unsigned p = vote_pred(in, w * WARP + i);

			ballot |= (uint32_t)p << i;
			all &= p;
			any |= p;
		}
		for (i = 0; i < WARP; i++) {
			x[OUT_D + w * WARP + i] = ballot;
			x[OUT_E + w * WARP + i] = all | (any << 1) |
			    ((all || !any) << 2);
		}
	}
}

/* 9.7.13 redux.sync: add, min (unsigned) and max (signed) of a over the warp in
 * d, e and f, and lane 0 of each warp writes the and, the or and the xor to the
 * scratch words 3 * warp .. 3 * warp + 2. */
static void
ref_redux(const uint32_t *in, uint32_t *x)
{
	for (unsigned w = 0; w < THREADS / WARP; w++) {
		uint32_t sum = 0, min = 0xffffffffu;
		int32_t max = INT32_MIN;

		for (unsigned i = 0; i < WARP; i++) {
			uint32_t a = in[IN_A + w * WARP + i];

			sum += a;
			if (a < min)
				min = a;
			if ((int32_t)a > max)
				max = (int32_t)a;
		}
		for (unsigned i = 0; i < WARP; i++) {
			x[OUT_D + w * WARP + i] = sum;
			x[OUT_E + w * WARP + i] = min;
			x[OUT_F + w * WARP + i] = (uint32_t)max;
		}
		uint32_t and = 0xffffffffu, or = 0, xor = 0;

		for (unsigned i = 0; i < WARP; i++) {
			uint32_t a = in[IN_A + w * WARP + i];

			and &= a;
			or |= a;
			xor ^= a;
		}
		x[SCRATCH + 3 * w] = and;
		x[SCRATCH + 3 * w + 1] = or;
		x[SCRATCH + 3 * w + 2] = xor;
	}
}

/* 9.7.20.2.3 vsub4, default selectors (a bytes 0..3, b bytes 0..3) and mask:
 * the merge form keeps the low byte of each difference; the three results are
 * unsigned, signed, and a signed a with an unsigned b.  The compiler refuses
 * .sat, the accumulate form and a mask. */
static void
ref_vsub4(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i], b = in[IN_B + i];
		uint32_t merge = 0, smerge = 0, mixed = 0;

		for (unsigned k = 0; k < 4; k++) {
			int32_t t = (int32_t)byte_of(a, k) - (int32_t)byte_of(b, k);
			int32_t ts = sbyte_of(a, k) - sbyte_of(b, k);

			merge |= ((uint32_t)t & 0xffu) << (8 * k);
			smerge |= ((uint32_t)ts & 0xffu) << (8 * k);
			mixed |= (((uint32_t)(sbyte_of(a, k) - (int32_t)byte_of(b, k))) & 0xffu) << (8 * k);
		}
		x[OUT_D + i] = merge;
		x[OUT_E + i] = smerge;
		x[OUT_F + i] = mixed;
	}
}

/* 9.7.20.2.4 vset4: each byte compares to 1 or 0 and lands in its byte.  The
 * compiler takes .eq and .ne and no accumulate form. */
static void
ref_vset4(const uint32_t *in, uint32_t *x)
{
	for (unsigned i = 0; i < THREADS; i++) {
		uint32_t a = in[IN_A + i], b = in[IN_B + i];
		uint32_t eq = 0, ne = 0, une = 0;

		for (unsigned k = 0; k < 4; k++) {
			eq |= (uint32_t)(byte_of(a, k) == byte_of(b, k)) << (8 * k);
			ne |= (uint32_t)(sbyte_of(a, k) != sbyte_of(b, k)) << (8 * k);
			une |= (uint32_t)(byte_of(a, k) != byte_of(b, k)) << (8 * k);
		}
		x[OUT_D + i] = eq;
		x[OUT_E + i] = ne;
		x[OUT_F + i] = une;
	}
}

static void
ref_none(const uint32_t *in, uint32_t *x)
{
	(void)in;
	(void)x;
}

/* ---- the programs ------------------------------------------------------ */
/* scratch words at the start: add, max, or start at 0, min and and at all ones */
static void
scratch_init(uint32_t *in)
{
	in[SCRATCH + 3] = 0xffffffffu;
	in[SCRATCH + 4] = 0xffffffffu;
}
/* Registers: %a %b %c the inputs of the thread, %d %e %f its results (stored at
 * the arrays d, e, f), %t its number, %p %q predicates, %rd the address of its
 * word of array a (b is +256, c +512, d +768, e +1024, f +1280; %scr the first
 * scratch word, +2048 + ...), %n and %m scratch b32. */

#define SCRATCH_OFFSET (ARRAYS * THREADS * WORD_BYTES)

/* The word that a trap kernel writes before it traps: the proof that the kernel RAN (a launch that was refused writes nothing).
 * It goes to page-locked host memory that is mapped for the device (cuMemHostAlloc with CU_MEMHOSTALLOC_DEVICEMAP): the processor reads it
 * directly, whatever has become of the context after the exception.  The host passes the device address of that word in a scratch word
 * (TRAP_ADDRESS_BYTES); a kernel that finds no address stores nothing there.  A second copy goes to a scratch word of device memory
 * (TRAP_WORD_BYTES): it is READ BACK and PRINTED, with the result of the copy, and does not decide.  Both are stored volatile and
 * followed by a membar, so that they are in memory when the thread stops. */
#define TRAP_WORD_BYTES 32
#define TRAP_ADDRESS_BYTES 40
#define TRAP_WORD_VALUE 0x7a5a7a5au
#define TRAP_WORD_STORE "ld.global.b64 %sx,[%scr+40]; setp.ne.u64 %q,%sx,0; mov.b32 %n,0x7a5a7a5a;" \
	" @%q st.volatile.global.b32 [%sx],%n; @%q membar.sys; st.volatile.global.b32 [%scr+32],%n; membar.gl;"
enum { TRAP_WAIT_MILLISECONDS = 2000, NANOSECONDS_PER_MILLISECOND = 1000000 };

static const struct scalar_case cases[] = {
	{ "scalar_mad", "mad.lo.s32 %d,%a,%b,%c;", ref_mad, 0, CUDA_SUCCESS },
	{ "scalar_div", "mov.b32 %n,%b; setp.eq.u32 %p,%n,0; @%p mov.b32 %n,3;"
	    "setp.eq.u32 %p,%n,0xffffffff; @%p mov.b32 %n,3;"
	    "div.s32 %d,%a,%n; div.u32 %e,%a,%n;"
	    "and.b32 %n,%a,0x007fffff; or.b32 %n,%n,0x3f800000;"
	    "and.b32 %m,%t,7; shl.b32 %m,%m,23; or.b32 %n,%n,%m;"
	    "and.b32 %x,%b,0x007fffff; or.b32 %x,%x,0x3f800000;"
	    "add.u32 %m,%t,3; and.b32 %m,%m,7; shl.b32 %m,%m,23; or.b32 %x,%x,%m;"
	    "div.rn.f32 %f,%n,%x;", ref_div, 0, CUDA_SUCCESS },
	{ "scalar_bfe", "bfe.u32 %d,%a,4,8; bfe.s32 %e,%a,4,8; bfe.s32 %f,%a,16,16;",
	    ref_bfe, 0, CUDA_SUCCESS },
	{ "scalar_dp4a", "dp4a.u32.u32 %d,%a,%b,%c; dp4a.s32.s32 %e,%a,%b,%c;",
	    ref_dp4a, 0, CUDA_SUCCESS },
	{ "scalar_selp", "and.b32 %n,%c,1; setp.ne.u32 %p,%n,0;"
	    "selp.b32 %d,%a,%b,%p;", ref_selp, 0, CUDA_SUCCESS },
	{ "scalar_barrier", "add.u64 %sw,%sa,%rt; st.shared.b32 [%sw],%a; bar.sync 0;"
	    "add.u32 %n,%t,32; and.b32 %n,%n,63; shl.b32 %n,%n,2;"
	    "cvt.u64.u32 %sx,%n; add.u64 %sx,%sa,%sx; ld.shared.b32 %d,[%sx];",
	    ref_barrier, 0, CUDA_SUCCESS },
	{ "scalar_membar", "mov.b32 %d,%a; setp.eq.u32 %p,%t,0; @%p bra produce;"
	    "setp.eq.u32 %p,%t,32; @!%p bra finish; mov.u32 %n,0;"
	    "wait: ld.volatile.global.b32 %m," MEMBAR_FLAG_ADDR "; setp.ne.u32 %p,%m,0;"
	    "@%p bra seen; add.u32 %n,%n,1; setp.lt.u32 %p,%n,20000000;"
	    "@%p bra wait; mov.b32 %d,0xdead0000; bra finish;"
	    "seen: membar.gl; ld.volatile.global.b32 %d," MEMBAR_DATA_ADDR "; bra finish;"
	    "produce: xor.b32 %n,%a,0x5a5a5a5a; st.global.b32 " MEMBAR_DATA_ADDR ",%n;"
	    "membar.cta; membar.gl; membar.sys; fence.sc.gpu; fence.acq_rel.sys;"
	    "mov.u32 %m,1; st.volatile.global.b32 " MEMBAR_FLAG_ADDR ",%m; finish:",
	    ref_membar, 0, CUDA_SUCCESS },
	{ "scalar_membar_noflag", "mov.b32 %d,%a; setp.eq.u32 %p,%t,0; @%p bra produce;"
	    "setp.eq.u32 %p,%t,32; @!%p bra finish; mov.u32 %n,0;"
	    "wait: ld.volatile.global.b32 %m," MEMBAR_FLAG_ADDR "; setp.ne.u32 %p,%m,0;"
	    "@%p bra seen; add.u32 %n,%n,1; setp.lt.u32 %p,%n,20000000;"
	    "@%p bra wait; mov.b32 %d,0xdead0000; bra finish;"
	    "seen: membar.gl; ld.volatile.global.b32 %d," MEMBAR_DATA_ADDR "; bra finish;"
	    "produce: xor.b32 %n,%a,0x5a5a5a5a; st.global.b32 " MEMBAR_DATA_ADDR ",%n;"
	    "membar.cta; membar.gl; membar.sys; fence.sc.gpu; fence.acq_rel.sys; finish:",
	    ref_membar_noflag, 0, CUDA_SUCCESS },
	{ "scalar_red", "red.global.add.u32 [%scr],%a; red.global.max.u32 [%scr+4],%a;"
	    "red.global.or.b32 [%scr+8],%a; red.global.min.u32 [%scr+12],%a;"
	    "red.global.and.b32 [%scr+16],%a;", ref_red, 0, CUDA_SUCCESS },
	{ "scalar_vote", "and.b32 %n,%a,3; setp.ne.u32 %q,%n,0; shr.u32 %m,%t,5; setp.eq.u32 %p,%m,1;"
	    "or.pred %q,%q,%p;"
	    "vote.sync.ballot.b32 %d,%q,0xffffffff;"
	    "vote.sync.all.pred %p,%q,0xffffffff; selp.b32 %e,1,0,%p;"
	    "vote.sync.any.pred %p,%q,0xffffffff; selp.b32 %n,2,0,%p; or.b32 %e,%e,%n;"
	    "vote.sync.uni.pred %p,%q,0xffffffff; selp.b32 %n,4,0,%p; or.b32 %e,%e,%n;",
	    ref_vote, 0, CUDA_SUCCESS },
	{ "scalar_redux", "redux.sync.add.u32 %d,%a,0xffffffff;"
	    "redux.sync.min.u32 %e,%a,0xffffffff; redux.sync.max.s32 %f,%a,0xffffffff;"
	    "redux.sync.and.b32 %x,%a,0xffffffff; redux.sync.or.b32 %y,%a,0xffffffff;"
	    "redux.sync.xor.b32 %z,%a,0xffffffff; and.b32 %n,%t,31;"
	    "setp.eq.u32 %p,%n,0; shr.u32 %n,%t,5; mul.wide.u32 %rt,%n,12;"
	    "add.u64 %rt,%scr,%rt; @%p st.global.b32 [%rt],%x;"
	    "@%p st.global.b32 [%rt+4],%y; @%p st.global.b32 [%rt+8],%z;",
	    ref_redux, 0, CUDA_SUCCESS },
	{ "scalar_vsub4", "vsub4.u32.u32.u32 %d,%a,%b,%c;"
	    "vsub4.s32.s32.s32 %e,%a,%b,%c;"
	    "vsub4.s32.u32.u32 %f,%a,%b,%c;", ref_vsub4, 0, CUDA_SUCCESS },
	{ "scalar_vset4", "vset4.u32.u32.eq %d,%a,%b,%c;"
	    "vset4.s32.s32.ne %e,%a,%b,%c; vset4.u32.u32.ne %f,%a,%b,%c;",
	    ref_vset4, 0, CUDA_SUCCESS },
	{ "scalar_trap", TRAP_WORD_STORE " setp.eq.u32 %p,%t,0; @%p trap;", ref_none, 1, CUDA_ERROR_LAUNCH_FAILED },
	{ "scalar_brkpt", TRAP_WORD_STORE " brkpt;", ref_none, 1, CUDA_ERROR_LAUNCH_FAILED },
	/* The controls of the two above: the same kernel without the instruction must complete, so a failure of the other two is the
	 * instruction and not the launch.  The trap control keeps the predicated path of lane 0 and puts a move where the trap is. */
	{ "scalar_trap_control", "setp.eq.u32 %p,%t,0; @%p mov.b32 %d,0;", ref_none, 0, CUDA_SUCCESS },
	{ "scalar_brkpt_control", "mov.b32 %d,0;", ref_none, 0, CUDA_SUCCESS },
};

static const struct scalar_case *
find_case(const char *name)
{
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		if (strcmp(name, cases[i].name) == 0)
			return (&cases[i]);
	return (NULL);
}

static int
kernel_text(const struct scalar_case *c, char *text, size_t size)
{
	int n = snprintf(text, size,
	    ".version 8.8\n.target sm_120\n.address_size 64\n"
	    ".visible .entry probe(.param .u64 ptr) {\n"
	    ".reg .b64 %%rd; .reg .b64 %%scr; .reg .b64 %%rt; .reg .b64 %%sa; .reg .b64 %%sw; .reg .b64 %%sx;"
	    " .reg .b32 %%a; .reg .b32 %%b; .reg .b32 %%c; .reg .b32 %%d;"
	    " .reg .b32 %%e; .reg .b32 %%f; .reg .b32 %%t; .reg .b32 %%n;"
	    " .reg .b32 %%m; .reg .b32 %%o; .reg .b32 %%x; .reg .b32 %%y; .reg .b32 %%z;"
	    " .reg .pred %%p; .reg .pred %%q;\n"
	    ".shared .align 4 .b8 sh[%d];\n"
	    "ld.param.u64 %%rd,[ptr]; mov.u32 %%t,%%tid.x; shl.b32 %%o,%%t,2;"
	    " cvt.u64.u32 %%rt,%%o; add.u64 %%scr,%%rd,%d; add.u64 %%rd,%%rd,%%rt;\n"
	    "ld.global.b32 %%a,[%%rd]; ld.global.b32 %%b,[%%rd+%d];"
	    " ld.global.b32 %%c,[%%rd+%d];\n"
	    "mov.b32 %%d,0; mov.b32 %%e,0; mov.b32 %%f,0; mov.u64 %%sa,sh;\n"
	    "%s\n"
	    "st.global.b32 [%%rd+%d],%%d; st.global.b32 [%%rd+%d],%%e;"
	    " st.global.b32 [%%rd+%d],%%f; ret;}\n",
	    THREADS * WORD_BYTES, SCRATCH_OFFSET, THREADS * WORD_BYTES,
	    2 * THREADS * WORD_BYTES, c->code, OUT_D * WORD_BYTES,
	    OUT_E * WORD_BYTES, OUT_F * WORD_BYTES);

	return (n < 0 || (size_t)n >= size ? -1 : 0);
}

void
scalar_names(FILE *out)
{
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		fprintf(out, "%s\n", cases[i].name);
	fprintf(out, "scalar_selftest\n");
}

/* Print the program of an exercise, no card: 0 printed, -1 unknown. */
int
scalar_dump(const char *name)
{
	const struct scalar_case *c = find_case(name);
	char text[PTX_BYTES];

	if (c == NULL || kernel_text(c, text, sizeof(text)) != 0)
		return (-1);
	fputs(text, stdout);
	return (0);
}

/* The references against numbers worked out by hand from the manual. */
static int
selftest_check(const char *what, uint32_t got, uint32_t want)
{
	if (got == want)
		return (0);
	printf("scalar_selftest: %s is %#x, the manual gives %#x\n", what, got, want);
	return (1);
}

/*
 * The verdict on a launch that must trap (trap, brkpt).  Three things have to be told apart, and only the word that the kernel wrote
 * before the instruction (TRAP_WORD_VALUE, read back after the launch) says which one it was:
 *   - the launch was REFUSED before anything ran (the launch returned an error and the word is not there): the instruction was never
 *     reached, so nothing is known about it;
 *   - the trap RAN and the error came with the SYNCHRONIZATION: the launch returned success, the word is there, and the synchronizing
 *     call returned the expected error;
 *   - the trap RAN and the error came with the LAUNCH: the launch itself returned the expected error, and the word is there.
 * A pass needs the word and the expected error.  A launch error without the word is a refused launch; success all the way is a kernel
 * that completed; an error that is not the expected one fails whatever the word says; and an error with a word that cannot be read
 * back (the context is not usable after the exception, so the copy failed) proves nothing, which is a failure of the row, not a pass.
 *
 * WHEN THE ERROR COMES.  NVIDIA's programming guide says a kernel launch is asynchronous and that errors of kernels in a stream "may not
 * be propagated back to the user at run-time until the stream is synchronized"; the driver reference for cuLaunchKernel says only that
 * the call "may also return error codes from previous, asynchronous launches"; the reference for cudaErrorLaunchFailure (719) says "An
 * exception occurred on the device while executing a kernel" and that it "leaves the process in an inconsistent state" (any further work
 * returns the same error).  So by the documentation the error of a trap comes LATER, with the synchronization or a later call, and not
 * with the launch that started the kernel.  Our libcuda waits for the kernel inside the launch (cuda_nvrm_launch.c), so on a card of
 * ours the error comes EARLY, with the launch: the outcome TRAP_AT_LAUNCH.  The row passes for "the trap works" (the kernel ran and the
 * exception was reported) and the printed line says that the error came early: it is a difference of timing from the documented
 * behaviour, a defect of libcuda that has its own line (Review-open) and is not softened here.
 *
 * WHERE THE EXPECTED ERROR COMES FROM.  CUDA_ERROR_LAUNCH_FAILED is the expectation of OUR library for both instructions:
 * cuda_nvrm_launch.c reports EVERY device exception as that error.  A run on a card of ours thus cannot settle which error the
 * instruction gives under NVIDIA's CUDA; that is what trap_reference.cu in this directory is for (nvcc trap_reference.cu -o
 * trap_reference; run as "trap_reference control", "trap_reference trap" and "trap_reference brkpt": the context does not survive an
 * exception), and trap and brkpt are separate cases because they need not end the same way.
 */
enum trap_outcome {
	TRAP_AT_SYNC,		/* pass: ran, the error came with the synchronization (the documented timing) */
	TRAP_AT_LAUNCH,		/* pass: ran, the error came with the launch (early) */
	TRAP_REFUSED,		/* the launch was refused before anything ran */
	TRAP_COMPLETED,		/* the kernel completed: no trap fired */
	TRAP_WRONG_ERROR,	/* an error that is not the expected one */
	TRAP_NO_PROOF		/* the expected error came and the word of the kernel is not there: nothing shows that it ran */
};

static enum trap_outcome
trap_verdict(CUresult launched, CUresult synced, CUresult expected, int word_seen, const char **why)
{
	if (launched != CUDA_SUCCESS && launched != expected && word_seen) {
		*why = "the launch ended with an error other than the expected one";
		return (TRAP_WRONG_ERROR);
	}
	if (launched != CUDA_SUCCESS && !word_seen) {
		*why = "the launch itself was refused, so no trap ran: the word of the kernel is not there";
		return (TRAP_REFUSED);
	}
	if (launched == CUDA_SUCCESS && synced == CUDA_SUCCESS) {
		*why = "the kernel completed: no trap fired";
		return (TRAP_COMPLETED);
	}
	if (launched == CUDA_SUCCESS && synced != expected) {
		*why = "the synchronization failed with an error other than the expected one";
		return (TRAP_WRONG_ERROR);
	}
	if (!word_seen) {
		*why = "the expected error came but the word the kernel writes before the trap is not there: nothing shows that the kernel ran";
		return (TRAP_NO_PROOF);
	}
	if (launched == CUDA_SUCCESS) {
		*why = "the kernel ran and the trap fired: the error came with the synchronization";
		return (TRAP_AT_SYNC);
	}
	*why = "the kernel ran and the trap fired: the error came EARLY, with the launch (the documented place is the synchronization)";
	return (TRAP_AT_LAUNCH);
}

static int
trap_failed(enum trap_outcome outcome)
{
	return (outcome != TRAP_AT_SYNC && outcome != TRAP_AT_LAUNCH);
}

/* The controls of the trap verdict: it must be able to fail.  Only the word and the expected error together pass. */
static int
selftest_trap_verdicts(void)
{
	static const struct {
		const char *what;
		CUresult launched, synced, expected;
		int word;
		enum trap_outcome outcome;
	} rows[] = {
		{ "a trap, the error with the synchronization", CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_AT_SYNC },
		{ "a trap, the error with the launch", CUDA_ERROR_LAUNCH_FAILED, CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_AT_LAUNCH },
		{ "a launch refused before anything ran", CUDA_ERROR_INVALID_VALUE, CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, 0, TRAP_REFUSED },
		{ "a launch error that looks like the trap's, with no word", CUDA_ERROR_LAUNCH_FAILED, CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, 0,
		    TRAP_REFUSED },
		{ "the error with the synchronization and no word", CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, CUDA_ERROR_LAUNCH_FAILED, 0, TRAP_NO_PROOF },
		{ "a kernel that completes", CUDA_SUCCESS, CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_COMPLETED },
		{ "an error of another kind at synchronization", CUDA_SUCCESS, CUDA_ERROR_INVALID_VALUE, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_WRONG_ERROR },
		{ "an out-of-memory at synchronization", CUDA_SUCCESS, CUDA_ERROR_OUT_OF_MEMORY, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_WRONG_ERROR },
		{ "another error with the launch and the word", CUDA_ERROR_INVALID_VALUE, CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, 1, TRAP_WRONG_ERROR },
		/* The expectation is a field of the case: an instruction that ends another way is judged by its own error. */
		{ "an error the case does not expect", CUDA_SUCCESS, CUDA_ERROR_LAUNCH_FAILED, CUDA_ERROR_OUT_OF_MEMORY, 1, TRAP_WRONG_ERROR },
		{ "the error another case expects", CUDA_SUCCESS, CUDA_ERROR_OUT_OF_MEMORY, CUDA_ERROR_OUT_OF_MEMORY, 1, TRAP_AT_SYNC },
	};
	const char *why;
	int bad = 0;

	for (size_t i = 0; i < sizeof(rows) / sizeof(*rows); i++)
		bad += selftest_check(rows[i].what,
		    (uint32_t)trap_verdict(rows[i].launched, rows[i].synced, rows[i].expected, rows[i].word, &why), (uint32_t)rows[i].outcome);
	return (bad);
}

/* The bounded wait for the word: it returns at once when the word is there, gives up when it never comes, and sees a word that arrives. */
static int host_word_wait(const volatile uint32_t *word, uint32_t want, unsigned milliseconds);

struct late_word {
	volatile uint32_t *word;
	unsigned delay_milliseconds;
};

static void *
write_late(void *argument)
{
	const struct late_word *late = argument;
	const struct timespec delay = { 0, (long)late->delay_milliseconds * NANOSECONDS_PER_MILLISECOND };

	nanosleep(&delay, NULL);
	*late->word = TRAP_WORD_VALUE;
	return (NULL);
}

static int
selftest_host_word_wait(void)
{
	volatile uint32_t word = TRAP_WORD_VALUE;
	struct late_word late = { &word, 20 };
	pthread_t thread;
	int bad = 0;

	bad += selftest_check("a word that is there", (uint32_t)host_word_wait(&word, TRAP_WORD_VALUE, 0), 1);
	word = 0;
	bad += selftest_check("a word that never comes", (uint32_t)host_word_wait(&word, TRAP_WORD_VALUE, 30), 0);
	if (pthread_create(&thread, NULL, write_late, &late) != 0)
		return (bad + 1);
	bad += selftest_check("a word that comes late", (uint32_t)host_word_wait(&word, TRAP_WORD_VALUE, 1000), 1);
	pthread_join(thread, NULL);
	return (bad);
}

/* The words of scalar_membar: the flag starts down, the reference raises it, and the data word and the flag word are two words. */
static int
selftest_membar_words(void)
{
	static uint32_t in[WORDS], x[WORDS];
	int bad = 0;

	make_inputs(in);
	scratch_init(in);
	memcpy(x, in, sizeof(x));
	ref_membar(in, x);
	bad += selftest_check("the flag of membar starts down", in[MEMBAR_FLAG_WORD], 0);
	bad += selftest_check("the reference of membar raises the flag", x[MEMBAR_FLAG_WORD], MEMBAR_FLAG_UP);
	bad += selftest_check("the flag and the data are two words", MEMBAR_FLAG_WORD != MEMBAR_DATA_WORD, 1);
	ref_membar_noflag(in, x);
	bad += selftest_check("the control of membar leaves the flag down", x[MEMBAR_FLAG_WORD], 0);
	bad += selftest_check("the control of membar expects the consumer's poison", x[OUT_D + WARP], POISON);
	return (bad);
}

static int
selftest(void)
{
	static uint32_t in[ARRAYS * THREADS], x[ARRAYS * THREADS];
	int bad = 0;

	memset(in, 0, sizeof(in));
	/* bfe: pos 4 len 8 of 0xabcdef12 is 0xf1 (zero) and 0xfffffff1 (sign);
	 * len 0 is 0; pos 40 of a negative number is all ones when signed */
	bad += selftest_check("bfe.u32", (uint32_t)bfe_ref(0xabcdef12u, 4, 8, 0, 31), 0xf1);
	bad += selftest_check("bfe.s32", (uint32_t)bfe_ref(0xabcdef12u, 4, 8, 1, 31), 0xfffffff1u);
	bad += selftest_check("bfe len 0", (uint32_t)bfe_ref(0xffffffffu, 4, 0, 1, 31), 0);
	bad += selftest_check("bfe pos beyond msb", (uint32_t)bfe_ref(0x80000000u, 40, 8, 1, 31), 0xffffffffu);
	bad += selftest_check("bfe.s32 field past the msb", (uint32_t)bfe_ref(0x80000000u, 28, 8, 1, 31), 0xfffffff8u);
	in[IN_A] = 0x01020304u;	/* bytes 4 3 2 1 */
	in[IN_B] = 0x04030201u;	/* bytes 1 2 3 4 */
	in[IN_C] = 10;
	ref_dp4a(in, x);
	bad += selftest_check("dp4a.u32", x[OUT_D], 10 + 4 + 6 + 6 + 4);
	in[IN_A] = 0xff020304u;	/* bytes 4 3 2 -1 */
	ref_dp4a(in, x);
	bad += selftest_check("dp4a.s32", x[OUT_E], 10 + 4 + 6 + 6 - 4);
	in[IN_A] = 0x05040302u;	/* bytes 2 3 4 5 */
	in[IN_B] = 0x01020304u;	/* bytes 4 3 2 1 */
	in[IN_C] = 7;
	ref_vsub4(in, x);
	/* the differences are -2 0 2 4 */
	bad += selftest_check("vsub4 merge", x[OUT_D], 0x040200feu);
	bad += selftest_check("vsub4 mixed", x[OUT_F], 0x040200feu);
	ref_vset4(in, x);
	bad += selftest_check("vset4.eq", x[OUT_D], 0x00000100u);
	in[IN_A] = 0x00ff0080u;	/* signed bytes -128 0 -1 0 */
	in[IN_B] = 0x00000000u;
	ref_vset4(in, x);
	bad += selftest_check("vset4.s32.ne", x[OUT_E], 0x00010001u);
	bad += selftest_trap_verdicts();
	bad += selftest_host_word_wait();
	bad += selftest_membar_words();
	return (bad != 0);
}

/* A bounded wait for the word in host memory: the launch may return before the write is seen.  1 when it is there within the time. */
static int
host_word_wait(const volatile uint32_t *word, uint32_t want, unsigned milliseconds)
{
	const struct timespec tick = { 0, NANOSECONDS_PER_MILLISECOND };

	for (unsigned waited = 0; ; waited++) {
		if (*word == want)
			return (1);
		if (waited >= milliseconds)
			return (0);
		nanosleep(&tick, NULL);
	}
}

/* The witness in device memory (it does not decide): the result of the copy and what it holds, printed. */
static void
print_scratch_witness(CUdeviceptr ptr)
{
	uint32_t word = 0;
	CUresult copied = cuMemcpyDtoH(&word, ptr + SCRATCH_OFFSET + TRAP_WORD_BYTES, sizeof(word));
	const char *name = "unknown";

	cuGetErrorName(copied, &name);
	printf("the word in device memory after the launch (a witness that does not decide): the copy ended with %s, the word is %#x\n",
	    name, copied == CUDA_SUCCESS ? word : 0u);
}

/* A kernel that must trap: launch it, wait for the word in host memory, judge, and let everything go on the one way out. */
static int
run_must_fail(const struct scalar_case *c, CUfunction fn, CUdeviceptr ptr, CUmodule module, CUcontext ctx, void **params)
{
	void *host = NULL;
	CUdeviceptr mapped = 0;
	CUresult got = cuMemHostAlloc(&host, sizeof(uint32_t), CU_MEMHOSTALLOC_DEVICEMAP);
	CUresult launched, synced;
	const char *how = "unknown", *why = "", *which = "unknown";
	int word, failed;

	if (got == CUDA_SUCCESS)
		got = cuMemHostGetDevicePointer(&mapped, host, 0);
	if (got != CUDA_SUCCESS) {
		cuGetErrorName(got, &how);
		printf("%s: no way to prove that the kernel ran: page-locked host memory mapped for the device ended with %s\n", c->name, how);
		return (1);
	}
	*(volatile uint32_t *)host = 0;
	if (cuMemcpyHtoD(ptr + SCRATCH_OFFSET + TRAP_ADDRESS_BYTES, &mapped, sizeof(mapped)) != CUDA_SUCCESS)
		return (1);
	launched = cuLaunchKernel(fn, 1, 1, 1, THREADS, 1, 1, 0, NULL, params, NULL);
	synced = launched == CUDA_SUCCESS ? cuCtxSynchronize() : CUDA_SUCCESS;
	word = host_word_wait(host, TRAP_WORD_VALUE, TRAP_WAIT_MILLISECONDS);
	failed = trap_failed(trap_verdict(launched, synced, c->must_end_with, word, &why));
	cuGetErrorName(launched, &how);
	cuGetErrorName(synced, &which);
	printf("%s: the launch ended with %s, the synchronization with %s, the word of the kernel %s: %s\n", c->name, how, which,
	    word ? "is there" : "is not there", why);
	print_scratch_witness(ptr);
	/* The context may be unusable after a trap: the releases are tried and their errors are not the verdict. */
	(void)cuMemFree(ptr);
	(void)cuMemFreeHost(host);
	(void)cuModuleUnload(module);
	(void)cuCtxDestroy(ctx);
	return (failed);
}

/*
 * The words of the device memory of an exercise are eight arrays and the scratch words after them.  The kernel reads a, b and c, writes
 * d, e and f (and the scratch words of the exercises that use memory), and never touches g and h, the two spare arrays: they keep what
 * was uploaded, and the compare checks that they do, so a kernel that strays outside its outputs is caught.
 */
enum { OUTPUT_END = OUT_F + THREADS };

/* The words the device memory must hold after the case: the inputs, with the three output arrays zeroed and then written by the reference. */
static void
expected_words(const struct scalar_case *c, uint32_t *in, uint32_t *expect)
{
	unsigned i;

	make_inputs(in);
	scratch_init(in);
	memcpy(expect, in, WORDS * sizeof(*in));
	for (i = OUT_D; i < OUTPUT_END; i++)
		expect[i] = 0;
	c->ref(in, expect);
}

/* Compare the words the device returned with the expected ones, from the first output array on; the number that differ, the first eight shown. */
static unsigned
compare_words(const char *name, const uint32_t *expect, const uint32_t *got)
{
	unsigned i, failed = 0;

	for (i = OUT_D; i < WORDS; i++)
		if (got[i] != expect[i] && failed++ < 8)
			printf("%s word %u (array %c lane %u) expected %#x received %#x\n", name, i,
			    i < SCRATCH ? 'a' + (int)(i / THREADS) : 's', i % THREADS, expect[i], got[i]);
	printf("%s %u of %u words differ\n", name, failed, WORDS - OUT_D);
	return (failed);
}

int
scalar_exercise(const char *name)
{
	static uint32_t in[WORDS], expect[WORDS], got[WORDS];
	const struct scalar_case *c = find_case(name);
	char text[PTX_BYTES];
	CUcontext ctx;
	CUmodule module;
	CUfunction fn;
	CUdeviceptr ptr;
	void *params[] = { &ptr };
	unsigned failed;

	if (strcmp(name, "scalar_selftest") == 0)
		return (selftest());
	if (c == NULL)
		return (-1);
	expected_words(c, in, expect);
	if (kernel_text(c, text, sizeof(text)) != 0)
		return (1);
	if (device_load(text, &ctx, &module, &fn) != 0)
		return (1);
	CHECK(cuMemAlloc(&ptr, sizeof(in)));
	CHECK(cuMemcpyHtoD(ptr, in, sizeof(in)));
	if (c->must_fail)
		return (run_must_fail(c, fn, ptr, module, ctx, params));
	if (device_launch(fn, THREADS, params) != 0)
		return (1);
	CHECK(cuMemcpyDtoH(got, ptr, sizeof(got)));
	CHECK(cuMemFree(ptr));
	if (device_unload(module, ctx) != 0)
		return (1);
	failed = compare_words(name, expect, got);
	return (failed != 0);
}
