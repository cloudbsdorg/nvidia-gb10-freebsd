/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_MATRIX_ADD_RUNTIME_H_
#define CB_MATRIX_ADD_RUNTIME_H_

#include <cuda_runtime_api.h>

#include "matrix_add_math.h"

static inline cublasStatus_t
cb_matrix_read_device_scalar(const void *address, cudaDataType_t type,
    cudaStream_t stream, struct cb_vector_value *result)
{
	union {
		float f32;
		double f64;
		struct cb_vector_pair_f32 c32;
		struct cb_vector_value c64;
	} storage;
	const size_t bytes = cb_vector_width(type);

	/* An omitted operand requires a zero factor. Only that case needs
	 * the value on the host before submission. */
	if (cudaMemcpyAsync(&storage, address, bytes, cudaMemcpyDeviceToHost,
	    stream) != cudaSuccess || cudaStreamSynchronize(stream) != cudaSuccess)
		return (CUBLAS_STATUS_EXECUTION_FAILED);
	*result = cb_vector_value_at(&storage, type, 0);
	return (CUBLAS_STATUS_SUCCESS);
}

#endif /* CB_MATRIX_ADD_RUNTIME_H_ */
