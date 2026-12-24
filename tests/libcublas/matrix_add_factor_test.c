/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * matrix_add_factor_test.c - the factor of an operand of the matrix
 * addition (cb_matrix_add_factor of matrix_add_math.h): the value in device
 * memory when the caller gave one, the value on the host otherwise, and
 * nothing at all when the operand has no data.  It holds the flags of a
 * view as well.
 */
#include <stdio.h>

#include "matrix_add_math.h"

/* The value in device memory of each factor, and the value on the host. */
static const double alpha_device_value = 5.0, beta_device_value = 7.0;
static const struct cb_vector_value host_value = { 2.0, 0.0 };

static unsigned failures;

static void
fail(const char *what)
{
	printf("FAIL: %s\n", what);
	failures++;
}

static bool
is_zero(struct cb_vector_value value)
{
	return (value.re == 0.0 && value.im == 0.0);
}

/* The factor of an operand with data: the value in device memory when the
 * caller gave one, the value on the host otherwise. */
static void
check_factor_with_data(void)
{
	const struct cb_matrix_add_view view = { .data = &alpha_device_value };
	struct cb_vector_value factor;

	factor = cb_matrix_add_factor(&view, &alpha_device_value, host_value,
	    CUDA_R_64F);
	if (factor.re != alpha_device_value || factor.im != 0.0)
		fail("the factor of an operand with a device scalar is not the "
		    "value in device memory");

	factor = cb_matrix_add_factor(&view, NULL, host_value, CUDA_R_64F);
	if (factor.re != host_value.re || factor.im != host_value.im)
		fail("the factor of an operand without a device scalar is not "
		    "the value on the host");
}

/* An operand without data has no factor: the address of its scalar in
 * device memory may be unreadable then, and the factor must not be read.
 * The address is one that cannot be read, so that a factor read before the
 * test of the data faults instead of answering a value. */
static void
check_factor_without_data(void)
{
	const struct cb_matrix_add_view view = { .data = NULL };
	struct cb_vector_value factor;

	factor = cb_matrix_add_factor(&view, (const void *)(uintptr_t)1,
	    host_value, CUDA_R_64F);
	if (!is_zero(factor))
		fail("the factor of an operand without data is not zero");
}

/* The flags of an operation: N reads the matrix as it is, T reads it
 * transposed, and C reads it transposed and conjugated. */
static void
check_operation_flags(void)
{
	const struct cb_matrix_add_view plain = {
	    .flags = cb_matrix_add_op_flags(CUBLAS_OP_N)
	};
	const struct cb_matrix_add_view transposed = {
	    .flags = cb_matrix_add_op_flags(CUBLAS_OP_T)
	};
	const struct cb_matrix_add_view conjugated = {
	    .flags = cb_matrix_add_op_flags(CUBLAS_OP_C)
	};

	if (cb_matrix_add_is_transposed(&plain) ||
	    cb_matrix_add_is_conjugate(&plain))
		fail("the flags of the operation N are not empty");
	if (!cb_matrix_add_is_transposed(&transposed) ||
	    cb_matrix_add_is_conjugate(&transposed))
		fail("the flags of the operation T are not those of a transpose");
	if (!cb_matrix_add_is_transposed(&conjugated) ||
	    !cb_matrix_add_is_conjugate(&conjugated))
		fail("the flags of the operation C are not those of a conjugate "
		    "transpose");
	if (cb_matrix_add_flags_transposed(
	    cb_matrix_add_op_flags((cublasOperation_t)99)))
		fail("the flags of an operation that is not a transpose read the "
		    "matrix transposed");
}

/* The row-major flag is the order of the storage, and it stands beside the
 * flags of the operation. */
static void
check_row_major_flag(void)
{
	const struct cb_matrix_add_view plain = { .flags = 0 };
	const struct cb_matrix_add_view row_major = {
	    .flags = CB_MATRIX_ADD_ROW_MAJOR
	};
	const struct cb_matrix_add_view row_major_conjugate = {
	    .flags = cb_matrix_add_op_flags(CUBLAS_OP_C) | CB_MATRIX_ADD_ROW_MAJOR
	};

	if (cb_matrix_add_is_row_major(&plain))
		fail("a view without the row-major flag is row major");
	if (!cb_matrix_add_is_row_major(&row_major) ||
	    cb_matrix_add_is_transposed(&row_major) ||
	    cb_matrix_add_is_conjugate(&row_major))
		fail("the row-major flag is not the flag of a row major view");
	if (!cb_matrix_add_is_row_major(&row_major_conjugate) ||
	    !cb_matrix_add_is_transposed(&row_major_conjugate) ||
	    !cb_matrix_add_is_conjugate(&row_major_conjugate))
		fail("the row-major flag and the flags of the operation do not "
		    "stand together");
}

/* The index of a cell: the column major and the row major views read it in
 * their own order, and the transpose swaps the row and the column. */
static void
check_index(void)
{
	const struct cb_matrix_add_view column_major = {
	    .rows = 3, .cols = 2, .ld = 4, .stride = 0
	};
	const struct cb_matrix_add_view row_major = {
	    .rows = 3, .cols = 2, .ld = 4, .stride = 0,
	    .flags = CB_MATRIX_ADD_ROW_MAJOR
	};
	const struct cb_matrix_add_view transposed = {
	    .rows = 3, .cols = 2, .ld = 4, .stride = 0,
	    .flags = CB_MATRIX_ADD_TRANSPOSE
	};

	if (cb_matrix_add_index(&column_major, 1, 2, 0) != 9)
		fail("the index of a cell of a column major view is not the "
		    "index of the column");
	if (cb_matrix_add_index(&row_major, 1, 2, 0) != 6)
		fail("the index of a cell of a row major view is not the index "
		    "of the row");
	if (cb_matrix_add_index(&transposed, 1, 2, 0) != 6)
		fail("the index of a cell of a transposed view is not the index "
		    "of the transposed cell");
}

/* The factors of a run: the factor of the first operand is the alpha and
 * the factor of the second the beta, and the cell adds them in that order.
 * A swap of the two would compute the wrong sum without any complaint. */
static void
check_factors_of_a_run(void)
{
	static const double first = 1.0, second = 2.0;
	static double result;
	const struct cb_matrix_add_job job = {
	    .a = { .data = &first, .rows = 1, .cols = 1, .type = CUDA_R_64F },
	    .b = { .data = &second, .rows = 1, .cols = 1, .type = CUDA_R_64F },
	    .c = { .rows = 1, .cols = 1, .ld = 1, .type = CUDA_R_64F },
	    .alpha = { .host = { 2.0, 0.0 } },
	    .beta = { .host = { 3.0, 0.0 } },
	    .output = &result,
	    .scale_type = CUDA_R_64F
	};
	struct cb_vector_value alpha, beta;

	cb_matrix_add_factors(&job, job.alpha.device, job.alpha.host,
	    job.beta.device, job.beta.host, &alpha, &beta);
	if (alpha.re != 2.0 || beta.re != 3.0)
		fail("the factors of a run are not the alpha and the beta of "
		    "the job");
	cb_matrix_add_cell(&job, 0, 0, 0);
	if (result != 2.0 * first + 3.0 * second)
		fail("the cell of a run is not the alpha of the first operand "
		    "and the beta of the second");
}

/* The arguments of a kernel: the job first, then the six factors in the
 * order the kernel takes them. */
static void
check_argument_order(void)
{
	struct cb_matrix_add_job job = {
	    .alpha = { .device = &alpha_device_value, .host = { 2.0, 3.0 } },
	    .beta = { .device = &beta_device_value, .host = { 5.0, 7.0 } }
	};

	CB_MATRIX_ADD_FACTOR_ARGUMENTS(&job);
	if (argv[0] != &job)
		fail("the first argument of a kernel is not the job");
	if (*(const void **)argv[1] != &alpha_device_value ||
	    *(const double *)argv[2] != job.alpha.host.re ||
	    *(const double *)argv[3] != job.alpha.host.im)
		fail("the arguments of the alpha are not in the order the kernel "
		    "takes them");
	if (*(const void **)argv[4] != &beta_device_value ||
	    *(const double *)argv[5] != job.beta.host.re ||
	    *(const double *)argv[6] != job.beta.host.im)
		fail("the arguments of the beta are not in the order the kernel "
		    "takes them");
}

/* The factors of a kernel: the prologue reads the value on the host and the
 * address in device memory of each factor, and the factor of the first
 * operand is the alpha. */
static void
check_factor_load(void)
{
	const struct cb_matrix_add_job job = {
	    .a = { .data = &alpha_device_value },
	    .b = { .data = &beta_device_value },
	    .alpha = { .device = &alpha_device_value },
	    .beta = { .device = &beta_device_value },
	    .scale_type = CUDA_R_64F
	};
	const void *alpha_device = &alpha_device_value;
	const double alpha_re = 2.0, alpha_im = 3.0;
	const void *beta_device = &beta_device_value;
	const double beta_re = 5.0, beta_im = 7.0;

	CB_MATRIX_ADD_FACTOR_LOAD(&job);
	if (alpha.re != alpha_device_value || beta.re != beta_device_value)
		fail("the factors of a kernel are not the alpha and the beta of "
		    "the job");
}

int
main(void)
{
	check_factor_with_data();
	check_factor_without_data();
	check_operation_flags();
	check_row_major_flag();
	check_index();
	check_factors_of_a_run();
	check_argument_order();
	check_factor_load();
	printf("matrix_add_factor_test: %u failures\n", failures);
	return (failures != 0);
}
