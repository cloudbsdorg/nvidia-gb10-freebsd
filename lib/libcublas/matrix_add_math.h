/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_MATRIX_ADD_MATH_H_
#define CB_MATRIX_ADD_MATH_H_

#include "vector_value.h"

/* The flags of a view.  They are one field and not three bytes: a kernel
 * takes the view by value, and the compiler loads a byte in the parameter
 * space with a load of four bytes and takes the bytes out with prmt, which
 * the native PTX compiler does not implement. */
enum cb_matrix_add_flag {
	CB_MATRIX_ADD_ROW_MAJOR = 1,
	CB_MATRIX_ADD_TRANSPOSE = 2,
	CB_MATRIX_ADD_CONJUGATE = 4
};

struct cb_matrix_add_view {
	const void *data;
	size_t rows, cols, ld, stride;
	int32_t batches;
	cudaDataType_t type;
	unsigned int flags;
};

/* The factor of an operand: the value the caller gave on the host and the
 * address of the value in device memory. */
struct cb_matrix_add_scalar {
	const void *device;
	struct cb_vector_value host;
};

/* What a run of the addition needs: the three views, where the result goes,
 * the type of the factors and the factors themselves. */
struct cb_matrix_add_job {
	struct cb_matrix_add_view a, b, c;
	struct cb_matrix_add_scalar alpha, beta;
	void *output;
	cudaDataType_t scale_type;
};

/* The six values of the factors of a run, in the order a kernel takes them
 * and a launcher passes them: the address of the value of the first factor
 * in device memory, the value of the first factor on the host, and the same
 * for the second factor.
 *
 * The list below is the one place the order is written: a kernel takes the
 * values as its parameters, and a launcher holds them in the six values of
 * the struct and passes their addresses in the order of the same list.  An
 * alpha and a beta have the same types, and a swap of the two would compute
 * the wrong sum without any complaint, so the order must not be written
 * twice.
 *
 * The factors are parameters of their own because a kernel that took them
 * from the job would select between the address of the value in the job and
 * the address in device memory, and read global memory at the offset of the
 * parameter. */
#define CB_MATRIX_ADD_FACTOR_LIST(X) \
	X(alpha_device, const void *), \
	X(alpha_re, double), \
	X(alpha_im, double), \
	X(beta_device, const void *), \
	X(beta_re, double), \
	X(beta_im, double)

/* The parameters of a kernel: the six values, in the order of the list. */
#define CB_MATRIX_ADD_FACTOR_PARAMETER(name, type) type name
#define CB_MATRIX_ADD_FACTOR_PARAMETERS \
	CB_MATRIX_ADD_FACTOR_LIST(CB_MATRIX_ADD_FACTOR_PARAMETER)

/* The addresses of the values, in the order of the list: the arguments of a
 * kernel, after the job.  The kernel takes the job by value, so the first
 * argument is the job itself. */
#define CB_MATRIX_ADD_FACTOR_ADDRESS(name, type) (void *)&arguments.name
#define CB_MATRIX_ADD_FACTOR_ARGUMENT_LIST \
	CB_MATRIX_ADD_FACTOR_LIST(CB_MATRIX_ADD_FACTOR_ADDRESS)

/* The values of the factors of a run, as a launcher holds them. */
struct cb_matrix_add_arguments {
	const void *alpha_device;
	double alpha_re, alpha_im;
	const void *beta_device;
	double beta_re, beta_im;
};

/* The values of the factors of a run, read from the job. */
static inline void
cb_matrix_add_arguments_read(struct cb_matrix_add_arguments *arguments,
    const struct cb_matrix_add_job *job)
{
	arguments->alpha_device = job->alpha.device;
	arguments->alpha_re = job->alpha.host.re;
	arguments->alpha_im = job->alpha.host.im;
	arguments->beta_device = job->beta.device;
	arguments->beta_re = job->beta.host.re;
	arguments->beta_im = job->beta.host.im;
}

/* The arguments of a kernel: the job first, then the six factors in the
 * order of the list. */
#define CB_MATRIX_ADD_FACTOR_ARGUMENTS(job) \
	struct cb_matrix_add_arguments arguments; \
	cb_matrix_add_arguments_read(&arguments, (job)); \
	void *argv[] = { (void *)(job), \
	    CB_MATRIX_ADD_FACTOR_ARGUMENT_LIST }

/* The factors of the run, in a kernel: the value on the host of each factor
 * and the factor itself. */
#define CB_MATRIX_ADD_FACTOR_LOAD(job) \
	const struct cb_vector_value alpha_host = { alpha_re, alpha_im }; \
	const struct cb_vector_value beta_host = { beta_re, beta_im }; \
	struct cb_vector_value alpha, beta; \
	cb_matrix_add_factors((job), alpha_device, alpha_host, beta_device, \
	    beta_host, &alpha, &beta)

/* Whether the flags say that the matrix is read transposed. */
static inline CB_HD bool
cb_matrix_add_flags_transposed(unsigned int flags)
{
	return ((flags & CB_MATRIX_ADD_TRANSPOSE) != 0);
}

static inline CB_HD bool
cb_matrix_add_is_transposed(const struct cb_matrix_add_view *view)
{
	return (cb_matrix_add_flags_transposed(view->flags));
}

/* The flags of a view for an operation: the matrix is read transposed, and
 * conjugated as well when the operation conjugates. */
static inline CB_HD unsigned int
cb_matrix_add_op_flags(cublasOperation_t op)
{
	unsigned int flags = 0;

	if (op == CUBLAS_OP_T || op == CUBLAS_OP_C)
		flags |= CB_MATRIX_ADD_TRANSPOSE;
	if (op == CUBLAS_OP_C)
		flags |= CB_MATRIX_ADD_CONJUGATE;
	return (flags);
}

static inline CB_HD bool
cb_matrix_add_is_row_major(const struct cb_matrix_add_view *view)
{
	return ((view->flags & CB_MATRIX_ADD_ROW_MAJOR) != 0);
}

static inline CB_HD bool
cb_matrix_add_is_conjugate(const struct cb_matrix_add_view *view)
{
	return ((view->flags & CB_MATRIX_ADD_CONJUGATE) != 0);
}

static inline CB_HD bool
cb_matrix_add_scalar_zero(struct cb_vector_value value)
{
	return (value.re == 0.0 && value.im == 0.0);
}

/* The factor of an operation: the value in device memory when the caller
 * gave one, the value on the host otherwise. */
static inline CB_HD struct cb_vector_value
cb_matrix_add_scale(const void *device, struct cb_vector_value host,
    cudaDataType_t scale_type)
{
	if (device == NULL)
		return (host);
	return (cb_vector_value_at(device, scale_type, 0));
}

/* The factor of an operand: the value in device memory when the caller gave
 * one, the value on the host otherwise.  The host value is a value and not
 * the address of a copy inside a by-value parameter: a kernel that selects
 * between a pointer and the address of a parameter reads global memory at
 * the offset of the parameter.
 *
 * An operand that has no data has no factor: the address of its scalar in
 * device memory may be unreadable then, and the factor must not be read. */
static inline CB_HD struct cb_vector_value
cb_matrix_add_factor(const struct cb_matrix_add_view *view,
    const void *device, struct cb_vector_value host, cudaDataType_t scale_type)
{
	if (view->data == NULL)
		return ((struct cb_vector_value){ 0.0, 0.0 });
	return (cb_matrix_add_scale(device, host, scale_type));
}

/* The factors of a run: the factor of each operand, with the value on the
 * host and the address in device memory apart.  The host backend and the
 * kernels read the factors here, so that they cannot disagree. */
static inline CB_HD void
cb_matrix_add_factors(const struct cb_matrix_add_job *job,
    const void *alpha_device, struct cb_vector_value alpha_host,
    const void *beta_device, struct cb_vector_value beta_host,
    struct cb_vector_value *alpha, struct cb_vector_value *beta)
{
	*alpha = cb_matrix_add_factor(&job->a, alpha_device, alpha_host,
	    job->scale_type);
	*beta = cb_matrix_add_factor(&job->b, beta_device, beta_host,
	    job->scale_type);
}

static inline CB_HD size_t
cb_matrix_add_index(const struct cb_matrix_add_view *view,
    size_t row, size_t col, size_t batch)
{
	if (cb_matrix_add_is_transposed(view)) {
		const size_t swap = row;

		row = col;
		col = swap;
	}
	return (batch * view->stride +
	    (cb_matrix_add_is_row_major(view) ? row * view->ld + col :
	    col * view->ld + row));
}

static inline CB_HD struct cb_vector_value
cb_matrix_add_scaled(const struct cb_matrix_add_view *view,
    struct cb_vector_value factor, cudaDataType_t scale_type,
    size_t row, size_t col, size_t batch)
{
	struct cb_vector_value value = { 0.0, 0.0 };

	if (view->data == NULL)
		return (value);
	if (!cb_matrix_add_scalar_zero(factor)) {
		value = cb_vector_value_at(view->data, view->type,
		    cb_matrix_add_index(view, row, col, batch));
		if (cb_matrix_add_is_conjugate(view))
			value.im = -value.im;
		value = cb_vector_product(factor, value, scale_type);
	}
	return (value);
}

/* One cell of the addition, with the factors of the run. */
static inline CB_HD void
cb_matrix_add_cell_factors(const struct cb_matrix_add_job *job,
    struct cb_vector_value alpha, struct cb_vector_value beta,
    size_t row, size_t col, size_t batch)
{
	const struct cb_vector_value a = cb_matrix_add_scaled(&job->a,
	    alpha, job->scale_type, row, col, batch);
	const struct cb_vector_value b = cb_matrix_add_scaled(&job->b,
	    beta, job->scale_type, row, col, batch);
	struct cb_vector_value result;

	if (cb_vector_wide(job->scale_type))
		result = (struct cb_vector_value){ a.re + b.re, a.im + b.im };
	else
		result = (struct cb_vector_value){
		    (float)a.re + (float)b.re, (float)a.im + (float)b.im
		};
	cb_vector_store_at(job->output, job->c.type,
	    cb_matrix_add_index(&job->c, row, col, batch), result);
}

/* One cell of the addition, with the factors of the job: the host backend
 * reads them there.  A kernel reads them from its own parameters and calls
 * the other one. */
static inline CB_HD void
cb_matrix_add_cell(const struct cb_matrix_add_job *job,
    size_t row, size_t col, size_t batch)
{
	struct cb_vector_value alpha, beta;

	cb_matrix_add_factors(job, job->alpha.device, job->alpha.host,
	    job->beta.device, job->beta.host, &alpha, &beta);
	cb_matrix_add_cell_factors(job, alpha, beta, row, col, batch);
}

#endif /* CB_MATRIX_ADD_MATH_H_ */
