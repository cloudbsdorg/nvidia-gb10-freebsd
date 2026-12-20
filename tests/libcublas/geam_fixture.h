/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GEAM_FIXTURE_H
#define CUBLAS_GEAM_FIXTURE_H

#include <stdio.h>
#include <stdlib.h>

#include <cublas_v2.h>

#define CHECK(test) do {                                                     \
	if (!(test)) {                                                        \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);     \
		exit(EXIT_FAILURE);                                           \
	}                                                                     \
} while (0)

#if GEAM_KIND == 1
typedef float scalar;
#define GEAM cublasSgeam
#elif GEAM_KIND == 2
typedef double scalar;
#define GEAM cublasDgeam
#elif GEAM_KIND == 3
typedef cuComplex scalar;
#define GEAM cublasCgeam
#elif GEAM_KIND == 4
typedef cuDoubleComplex scalar;
#define GEAM cublasZgeam
#endif

#if GEAM_KIND < 3
#define V(re, im) (re)
#define MATCH(value, re, im) ((value) == (re))
#else
#define V(re, im) { re, im }
#define MATCH(value, re, im) ((value).x == (re) && (value).y == (im))
#endif

enum { ROWS = 2, COLS = 3, LD = 3, B_LD = 4 };
static const scalar one = V(1, 0), two = V(2, 0), neg = V(-1, 0), zero = V(0, 0);
static const scalar input_a[COLS * LD] = {
	V(1, 0), V(2, 0), V(77, 0), V(3, 0), V(4, 0), V(77, 0),
	V(5, 0), V(6, 0), V(77, 0)
};
static const scalar input_bt[ROWS * B_LD] = {
	V(10, 0), V(20, 0), V(30, 0), V(99, 0),
	V(40, 0), V(50, 0), V(60, 0), V(99, 0)
};
static const scalar initial[COLS * LD] = {
	V(90, 0), V(90, 0), V(90, 0), V(90, 0), V(90, 0), V(90, 0),
	V(90, 0), V(90, 0), V(90, 0)
};

static void
check_rectangular(const scalar *c, int padding)
{
	CHECK(MATCH(c[0], -8, 0) && MATCH(c[1], -36, 0));
	CHECK(MATCH(c[3], -14, 0) && MATCH(c[4], -42, 0));
	CHECK(MATCH(c[6], -20, 0) && MATCH(c[7], -48, 0));
	CHECK(MATCH(c[2], padding, 0) && MATCH(c[5], padding, 0) &&
	    MATCH(c[8], padding, 0));
}
#endif
