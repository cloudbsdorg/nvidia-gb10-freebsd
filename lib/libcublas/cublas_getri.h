/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_GETRI_H_
#define CB_GETRI_H_

#include "lu_inverse_math.h"
#include "matrix_memory_region.h"

struct cb_getri_job {
	const void *factors, *output;
	const int *pivots;
	int *info;
	int batch;
	struct cb_lu_inverse shape;
};

/* Copy the object-pointer representation from its declared table type. */
static inline CB_HD void *
cb_inverse_batch_address(const void *table, size_t member)
{
	void *address;

	__builtin_memcpy(&address, (const unsigned char *)table +
	    member * sizeof(address), sizeof(address));
	return (address);
}

/* Inversion reads packed factors throughout the output writes. */
static inline CB_HD bool
cb_getri_members_valid(const struct cb_lu_inverse *shape, const void *factor,
    const void *output)
{
	const size_t width = cb_vector_width(shape->storage);
	const uint64_t column = (uint64_t)shape->order * width;
	const struct cb_memory_region a = {
		(uintptr_t)factor, column, (uint64_t)shape->lda * width,
		(uint64_t)shape->order
	};
	const struct cb_memory_region c = {
		(uintptr_t)output, column, (uint64_t)shape->ldc * width,
		(uint64_t)shape->order
	};

	return (cb_memory_region_fits(&a) && cb_memory_region_fits(&c) &&
	    !cb_memory_regions_overlap(&a, &c));
}

static inline CB_HD void
cb_getri_member(const struct cb_getri_job *job, size_t member)
{
	if (job->shape.order == 0) {
		job->info[member] = CB_INVERSE_SUCCESS;
		return;
	}

	const void *factor = cb_inverse_batch_address(job->factors, member);
	void *output = cb_inverse_batch_address(job->output, member);
	const int *pivots = job->pivots == NULL ? NULL :
	    job->pivots + member * job->shape.order;

	if (!cb_getri_members_valid(&job->shape, factor, output))
		return;
	job->info[member] = cb_lu_invert_from_factors(&job->shape, factor,
	    pivots, output);
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_getri_device(const struct cb_getri_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_GETRI_H_ */
