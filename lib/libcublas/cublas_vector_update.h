/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_UPDATE_H_
#define CB_VECTOR_UPDATE_H_

#include <stdint.h>

#include <cublas_v2.h>

#include "vector_value.h"

#ifdef __CUDACC__
#define CB_VECTOR_HD __host__ __device__
#else
#define CB_VECTOR_HD
#endif

enum cb_vector_update_op { CB_VECTOR_AXPY, CB_VECTOR_COPY, CB_VECTOR_SCAL };

struct cb_vector_update {
	enum cb_vector_update_op op;
	cudaDataType_t type;
	int n, incx, incy;
	int64_t start_x, start_y;
	const void *x, *device_alpha;
	void *y;
	struct cb_vector_value host_alpha;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_vector_update(const struct cb_vector_update *job,
    cudaStream_t stream);
#ifdef __cplusplus
}
#endif

/* An intermediate representation makes an exact same-cell copy safe and
 * preserves both complex components, including NaNs and signed zeros. */
#define CB_COPY_VECTOR_BITS(TYPE) do {                                       \
	unsigned char representation[sizeof(TYPE)];                        \
	const size_t width = sizeof(representation);                        \
	const char *source = (const char *)job->x + ix * width;              \
	char *target = (char *)job->y + iy * width;                           \
	__builtin_memcpy(representation, source, width);                    \
	__builtin_memcpy(target, representation, width);                    \
} while (0)

static inline CB_VECTOR_HD void
cb_vector_copy_cell(const struct cb_vector_update *job, int64_t ix, int64_t iy)
{
	if (job->type == CUDA_C_64F)
		CB_COPY_VECTOR_BITS(struct cb_vector_value);
	else if (job->type == CUDA_C_32F || job->type == CUDA_R_64F)
		CB_COPY_VECTOR_BITS(uint64_t);
	else
		CB_COPY_VECTOR_BITS(uint32_t);
}

#undef CB_COPY_VECTOR_BITS

static inline CB_VECTOR_HD void
cb_vector_update_cell(const struct cb_vector_update *job, int i)
{
	int64_t ix = job->start_x + (int64_t)i * job->incx;
	int64_t iy = job->start_y + (int64_t)i * job->incy;
	struct cb_vector_value alpha, value;

	if (job->op == CB_VECTOR_COPY) {
		cb_vector_copy_cell(job, ix, iy);
		return;
	}

	alpha = job->device_alpha == NULL ? job->host_alpha :
	    cb_vector_value_at(job->device_alpha, cb_vector_exec_type(job->type), 0);
	if (job->op == CB_VECTOR_SCAL) {
		value = cb_vector_product(alpha, cb_vector_value_at(job->y,
		    job->type, iy), job->type);
	} else {
		if (alpha.re == 0.0 && alpha.im == 0.0)
			return;
		value = cb_vector_madd(alpha, cb_vector_value_at(job->x, job->type, ix),
		    cb_vector_value_at(job->y, job->type, iy), job->type);
	}
	cb_vector_store_at(job->y, job->type, iy, value);
}
#endif /* CB_VECTOR_UPDATE_H_ */
