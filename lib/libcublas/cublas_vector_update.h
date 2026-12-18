/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_UPDATE_H_
#define CB_VECTOR_UPDATE_H_

#include <stdint.h>

#include <cublas_v2.h>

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
	double host_alpha;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_vector_update(const struct cb_vector_update *job,
    cudaStream_t stream);
#ifdef __cplusplus
}
#endif

/* Scalar and matrix arithmetic keep the precision of the entry point.
 * Copy uses fixed-size byte copies to preserve the source bit patterns. */
static inline CB_VECTOR_HD void
cb_vector_update_cell(const struct cb_vector_update *job, int i)
{
	int64_t ix = job->start_x + (int64_t)i * job->incx;
	int64_t iy = job->start_y + (int64_t)i * job->incy;

	if (job->type == CUDA_R_64F) {
		const double *x = (const double *)job->x;
		double *y = (double *)job->y;

		if (job->op == CB_VECTOR_COPY) {
			uint64_t bits;

			__builtin_memcpy(&bits, &x[ix], sizeof(bits));
			__builtin_memcpy(&y[iy], &bits, sizeof(bits));
			return;
		}
		double alpha = job->device_alpha == NULL ? job->host_alpha :
		    *(const double *)job->device_alpha;

		if (job->op == CB_VECTOR_SCAL)
			y[iy] *= alpha;
		else if (alpha != 0.0)
			y[iy] = __builtin_fma(alpha, x[ix], y[iy]);
	} else {
		const float *x = (const float *)job->x;
		float *y = (float *)job->y;

		if (job->op == CB_VECTOR_COPY) {
			uint32_t bits;

			__builtin_memcpy(&bits, &x[ix], sizeof(bits));
			__builtin_memcpy(&y[iy], &bits, sizeof(bits));
			return;
		}
		float alpha = job->device_alpha == NULL ? (float)job->host_alpha :
		    *(const float *)job->device_alpha;

		if (job->op == CB_VECTOR_SCAL)
			y[iy] *= alpha;
		else if (alpha != 0.0f)
			y[iy] = __builtin_fmaf(alpha, x[ix], y[iy]);
	}
}
#endif /* CB_VECTOR_UPDATE_H_ */
