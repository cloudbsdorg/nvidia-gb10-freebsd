// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// dp4a_test.cu - cuda-native SDK test input (Track #2433): __dp4a, __dp2a_lo
// and __dp2a_hi, the integer dot products with a 32-bit accumulator.
//
// Host side: the functions are host and device functions, so the host run
// is the software path, the one a device below sm_61 takes.  Every function
// is compared with a reference written apart from the header (a loop over
// the lanes in 64-bit arithmetic) over the edge values of each byte and each
// half and over a pseudo-random sweep; one line a function and mode.
//
// Device side: one kernel a function and signedness; from sm_61 each lowers
// to its dp4a or dp2a instruction (the "// isa:" lines), below sm_61 to none.

#include <stdio.h>
#include <stdint.h>

#include <cuda_runtime.h>

#include "check.h"

/* The header was read, and its working macros do not leak into the includer
 * (each is undefined at the end of cuda_native/dp4a.h). */
#ifndef CUDA_NATIVE_DP4A_H_
#error "cuda_native/dp4a.h was not included by <cuda_runtime.h>"
#endif
#ifdef CUDA_NATIVE_HAS_DP4A
#error "CUDA_NATIVE_HAS_DP4A leaks from cuda_native/dp4a.h: add #undef at its end"
#endif
#ifdef CUDA_NATIVE_DP4A_FIRST_ARCH
#error "CUDA_NATIVE_DP4A_FIRST_ARCH leaks from cuda_native/dp4a.h: add #undef at its end"
#endif
#ifdef CUDA_NATIVE_WRAPPER_HOST_ARCH
#error "CUDA_NATIVE_WRAPPER_HOST_ARCH leaks from cuda_native/dp4a.h: add #undef at its end"
#endif

#if defined(__CUDA_ARCH__)

// isa: k_dp4a_s|dp4a\.s32\.s32
extern "C" __global__ void k_dp4a_s(const int *in, int *out)
{
	out[0] = __dp4a(in[0], in[1], in[2]);
}

// isa: k_dp4a_u|dp4a\.u32\.u32
extern "C" __global__ void k_dp4a_u(const unsigned int *in, unsigned int *out)
{
	out[0] = __dp4a(in[0], in[1], in[2]);
}

// isa: k_dp2a_lo_s|dp2a\.lo\.s32\.s32
extern "C" __global__ void k_dp2a_lo_s(const int *in, int *out)
{
	out[0] = __dp2a_lo(in[0], in[1], in[2]);
}

// isa: k_dp2a_hi_s|dp2a\.hi\.s32\.s32
extern "C" __global__ void k_dp2a_hi_s(const int *in, int *out)
{
	out[0] = __dp2a_hi(in[0], in[1], in[2]);
}

// isa: k_dp2a_lo_u|dp2a\.lo\.u32\.u32
extern "C" __global__ void k_dp2a_lo_u(const unsigned int *in,
    unsigned int *out)
{
	out[0] = __dp2a_lo(in[0], in[1], in[2]);
}

// isa: k_dp2a_hi_u|dp2a\.hi\.u32\.u32
extern "C" __global__ void k_dp2a_hi_u(const unsigned int *in,
    unsigned int *out)
{
	out[0] = __dp2a_hi(in[0], in[1], in[2]);
}

#else /* host */

/* The reference: lane by lane in 64-bit arithmetic, the sum wrapped to 32
 * bits at the end (the instruction does not saturate). */
static unsigned int ref_dp4a(unsigned int a, unsigned int b, unsigned int c,
    int is_signed)
{
	int64_t sum = is_signed ? (int64_t)(int32_t)c : (int64_t)c;

	for (int lane = 0; lane < 4; lane++) {
		unsigned int ab = (a >> (8 * lane)) & 0xFFu;
		unsigned int bb = (b >> (8 * lane)) & 0xFFu;
		int64_t av = is_signed ? (int64_t)(int8_t)ab : (int64_t)ab;
		int64_t bv = is_signed ? (int64_t)(int8_t)bb : (int64_t)bb;

		sum += av * bv;
	}
	return (unsigned int)(uint64_t)sum;
}

/* dp2a: the two 16-bit lanes of a times two bytes of b: the bytes 0 and 1
 * for lo, the bytes 2 and 3 for hi. */
static unsigned int ref_dp2a(unsigned int a, unsigned int b, unsigned int c,
    int high, int is_signed)
{
	int64_t sum = is_signed ? (int64_t)(int32_t)c : (int64_t)c;

	for (int lane = 0; lane < 2; lane++) {
		unsigned int aw = (a >> (16 * lane)) & 0xFFFFu;
		unsigned int bb = (b >> (8 * (lane + (high ? 2 : 0)))) & 0xFFu;
		int64_t av = is_signed ? (int64_t)(int16_t)aw : (int64_t)aw;
		int64_t bv = is_signed ? (int64_t)(int8_t)bb : (int64_t)bb;

		sum += av * bv;
	}
	return (unsigned int)(uint64_t)sum;
}

/* The byte and word values that decide the result: zero, one, the signed
 * limits and the unsigned maximum. */
static const unsigned int byte_edges[] = { 0x00u, 0x01u, 0x7Fu, 0x80u, 0x81u,
    0xFFu };
static const unsigned int acc_edges[] = { 0x00000000u, 0x00000001u,
    0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x80000001u, 0x12345678u };
static const unsigned int half_edges[] = { 0x0000u, 0x0001u, 0x7FFFu, 0x8000u,
    0x8001u, 0xFFFFu, 0x00FFu, 0xFF00u };

#define NBYTE ((int)(sizeof byte_edges / sizeof byte_edges[0]))
#define NACC ((int)(sizeof acc_edges / sizeof acc_edges[0]))
#define NHALF ((int)(sizeof half_edges / sizeof half_edges[0]))
/* The words of four byte edges, and the words of two half edges. */
#define NBYTE_WORDS (NBYTE * NBYTE * NBYTE * NBYTE)
#define NHALF_WORDS (NHALF * NHALF)

static unsigned int byte_word(int index)
{
	unsigned int w = 0;

	for (int lane = 0; lane < 4; lane++) {
		w |= byte_edges[index % NBYTE] << (8 * lane);
		index /= NBYTE;
	}
	return w;
}

static unsigned int half_word(int index)
{
	return half_edges[index % NHALF] | (half_edges[index / NHALF] << 16);
}

static unsigned int rng_state = 0x2545F491u;

static unsigned int rng(void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

/* One function and mode: the number of cases and of mismatches. */
struct tally {
	long cases;
	long bad;
	unsigned int first_a, first_b, first_c, first_got, first_want;
};

static void note(struct tally *t, unsigned int a, unsigned int b,
    unsigned int c, unsigned int got, unsigned int want)
{
	if (t->cases++, got == want)
		return;
	if (t->bad++ == 0) {
		t->first_a = a;
		t->first_b = b;
		t->first_c = c;
		t->first_got = got;
		t->first_want = want;
	}
}

static void report(const char *name, const struct tally *t)
{
	if (t->bad == 0) {
		cn_pass++;
		printf("ok   %s: %ld cases match the reference\n", name, t->cases);
	} else {
		cn_fail++;
		printf("FAIL %s: %ld of %ld cases differ; first a=0x%08x b=0x%08x "
		    "c=0x%08x got 0x%08x want 0x%08x\n", name, t->bad, t->cases,
		    t->first_a, t->first_b, t->first_c, t->first_got,
		    t->first_want);
	}
}

/* Every a of the first list with every b of the second and every accumulator
 * edge, then a random sweep. */
template <class A, class B, class F>
static void sweep(int na, A a_of, int nb, B b_of, F check)
{
	for (int i = 0; i < na; i++)
		for (int j = 0; j < nb; j++)
			for (int k = 0; k < NACC; k++)
				check(a_of(i), b_of(j), acc_edges[k]);
	for (int r = 0; r < 200000; r++) {
		unsigned int a = rng(), b = rng(), c = rng();

		check(a, b, c);
	}
}

int main(void)
{
	struct tally t;

	t = tally();
	sweep(NBYTE_WORDS, byte_word, NBYTE_WORDS, byte_word, [&](unsigned int a, unsigned int b, unsigned int c) {
		note(&t, a, b, c, (unsigned int)__dp4a((int)a, (int)b, (int)c),
		    ref_dp4a(a, b, c, 1));
	});
	report("__dp4a signed", &t);

	t = tally();
	sweep(NBYTE_WORDS, byte_word, NBYTE_WORDS, byte_word, [&](unsigned int a, unsigned int b, unsigned int c) {
		note(&t, a, b, c, __dp4a(a, b, c), ref_dp4a(a, b, c, 0));
	});
	report("__dp4a unsigned", &t);

	for (int high = 0; high < 2; high++) {
		for (int is_signed = 1; is_signed >= 0; is_signed--) {
			char name[64];

			t = tally();
			sweep(NHALF_WORDS, half_word, NBYTE_WORDS, byte_word,
			    [&](unsigned int a, unsigned int b, unsigned int c) {
				unsigned int got;

				if (is_signed)
					got = high ? (unsigned int)__dp2a_hi((int)a, (int)b, (int)c)
					    : (unsigned int)__dp2a_lo((int)a, (int)b, (int)c);
				else
					got = high ? __dp2a_hi(a, b, c) : __dp2a_lo(a, b, c);
				note(&t, a, b, c, got, ref_dp2a(a, b, c, high, is_signed));
			});
			snprintf(name, sizeof name, "__dp2a_%s %s", high ? "hi" : "lo",
			    is_signed ? "signed" : "unsigned");
			report(name, &t);
		}
	}

	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* __CUDA_ARCH__ */
