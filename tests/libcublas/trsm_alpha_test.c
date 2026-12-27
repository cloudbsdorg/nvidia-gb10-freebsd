/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * trsm_alpha_test.c - the factor of a solve: the value of the operation on
 * the host, as the two doubles a kernel takes, and the address of the value
 * in device memory (trsm_alpha_host of trsm_math.h).
 */
#include <stdio.h>

#include "trsm_math.h"

static unsigned failures;

static void
fail(const char *what)
{
	printf("FAIL: %s\n", what);
	failures++;
}

static void
check_real(void)
{
	struct cb_trsm_job job = { .type = CB_TRSM_F64 };
	struct cb_trsm_factor factor = {0};

	job.alpha.real = 2.0;
	trsm_alpha_host(&job, NULL, &factor);
	if (factor.re != 2.0 || factor.im != 0.0)
		fail("the factor of a real solve is not the value on the host");
}

static void
check_single(void)
{
	struct cb_trsm_job job = { .type = CB_TRSM_F32 };
	struct cb_trsm_factor factor = {0};

	job.alpha.real = (double)2.5f;
	trsm_alpha_host(&job, NULL, &factor);
	if (factor.re != 2.5 || factor.im != 0.0)
		fail("the factor of a single precision solve is not the value "
		    "on the host");
}

static void
check_complex(void)
{
	struct cb_trsm_job job = { .type = CB_TRSM_C64 };
	struct cb_trsm_factor factor = {0};

	job.alpha.complex_f64.x = 2.0;
	job.alpha.complex_f64.y = -1.0;
	trsm_alpha_host(&job, NULL, &factor);
	if (factor.re != 2.0 || factor.im != -1.0)
		fail("the factor of a complex solve is not the value on the host");
}

static void
check_complex_single(void)
{
	struct cb_trsm_job job = { .type = CB_TRSM_C32 };
	struct cb_trsm_factor factor = {0};

	job.alpha.complex_f32.x = 2.0f;
	job.alpha.complex_f32.y = -1.0f;
	trsm_alpha_host(&job, NULL, &factor);
	if (factor.re != 2.0 || factor.im != -1.0)
		fail("the factor of a single precision complex solve is not the "
		    "value on the host");
}

/* The address of the value in device memory is kept: a kernel that took
 * the value on the host instead would solve with the wrong factor. */
static void
check_device(void)
{
	struct cb_trsm_job job = {
		.type = CB_TRSM_F64, .lda = 1, .order = 1, .vector_stride = 1
	};
	struct cb_trsm_factor factor = {0};
	const double diagonal = 2.0;
	const double in_device = 3.0;
	double rhs = 4.0;
	const struct cb_trsm_members members = { .a_ptr = &diagonal, .b_ptr = &rhs };

	job.alpha.real = 2.0;
	trsm_alpha_host(&job, &in_device, &factor);
	if (factor.device != &in_device)
		fail("the factor of a solve does not keep the address of the "
		    "value in device memory");
	if (factor.re != 0.0 || factor.im != 0.0)
		fail("a device factor must not use the host value");
	trsm_rhs_f64(&job, 0, 0, factor, members);
	if (rhs != 6.0)
		fail("TRSM did not solve with the device factor");
	rhs = 4.0;
	trsm_alpha_host(&job, NULL, &factor);
	trsm_rhs_f64(&job, 0, 0, factor, members);
	if (rhs != 4.0)
		fail("TRSM did not solve with the host factor");
}

/* A type the family does not know gives a factor of zero and not the
 * memory of the caller. */
static void
check_unknown_type(void)
{
	enum { UNKNOWN_TRSM_TYPE = -1 };
	struct cb_trsm_job job = { .type = (enum cb_trsm_type)UNKNOWN_TRSM_TYPE };
	struct cb_trsm_factor factor = { .re = 2.0, .im = -1.0 };

	trsm_alpha_host(&job, NULL, &factor);
	if (factor.re != 0.0 || factor.im != 0.0)
		fail("the factor of a solve of an unknown type is not zero");
}

int
main(void)
{
	check_real();
	check_single();
	check_complex();
	check_complex_single();
	check_device();
	check_unknown_type();
	printf("trsm_alpha_test: %u failures\n", failures);
	return (failures != 0);
}
