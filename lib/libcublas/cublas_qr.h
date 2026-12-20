/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_QR_H_
#define CB_QR_H_

#include "qr_factor_math.h"

struct cb_qr_job {
	const void *matrices, *taus;
	int m, n, lda, batch;
	cudaDataType_t type;
};

/* The export wrappers admit only the four native QR storage types. */
static inline CB_HD void *
cb_qr_batch_entry(const void *table, cudaDataType_t type, size_t member)
{
	switch (type) {
	case CUDA_R_32F:
		return (((float *const *)table)[member]);
	case CUDA_R_64F:
		return (((double *const *)table)[member]);
	case CUDA_C_32F:
		return (((cuComplex *const *)table)[member]);
	case CUDA_C_64F:
		return (((cuDoubleComplex *const *)table)[member]);
	default:
		return (NULL);
	}
}

enum cb_qr_table_state {
	CB_QR_TABLES_VALID,
	CB_QR_FIRST_TABLE_INVALID,
	CB_QR_SECOND_TABLE_INVALID
};

/* Device-resident tables are checked per member inside the kernel. */
static inline enum cb_qr_table_state
cb_qr_check_tables(const void *first, const void *second, cudaDataType_t type,
    int count, bool host)
{
	if (first == NULL)
		return (CB_QR_FIRST_TABLE_INVALID);
	if (second == NULL)
		return (CB_QR_SECOND_TABLE_INVALID);
	if (!host)
		return (CB_QR_TABLES_VALID);
	for (int member = 0; member < count; member++) {
		if (cb_qr_batch_entry(first, type, member) == NULL)
			return (CB_QR_FIRST_TABLE_INVALID);
		if (cb_qr_batch_entry(second, type, member) == NULL)
			return (CB_QR_SECOND_TABLE_INVALID);
	}
	return (CB_QR_TABLES_VALID);
}

static inline CB_HD void
cb_qr_factor_member(const struct cb_qr_job *job, size_t member)
{
	void *a = cb_qr_batch_entry(job->matrices, job->type, member);
	void *tau = cb_qr_batch_entry(job->taus, job->type, member);
	const int order = job->m < job->n ? job->m : job->n;

	/* Device-resident pointer tables cannot be inspected by the caller. */
	if (a == NULL || tau == NULL)
		return;
	for (int k = 0; k < order; k++)
		cb_vector_store_at(tau, job->type, k,
		    cb_qr_factor_column(job->type, a, job->m, job->n, job->lda, k));
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_qr_device(const struct cb_qr_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_QR_H_ */
