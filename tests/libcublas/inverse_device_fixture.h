/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_INVERSE_DEVICE_FIXTURE_H
#define CUBLAS_INVERSE_DEVICE_FIXTURE_H

#include "getri_fixture.h"
#include "solver_device_fixture.h"

template<typename Batch>
struct InverseDeviceBatch {
	Batch *values;
	const InverseBatchPointers pointers;
	const Element **a;
	Element **c;

	InverseDeviceBatch(Batch &layout, cudaStream_t stream)
	    : values(upload(layout, stream)),
	      pointers(inverse_batch_pointers(layout, values)),
	      a(upload(pointers.a, members, stream)),
	      c(upload(pointers.c, members, stream))
	{
	}

	~InverseDeviceBatch()
	{
		assert(cudaFree(c) == cudaSuccess);
		assert(cudaFree(a) == cudaSuccess);
		assert(cudaFree(values) == cudaSuccess);
	}

	InverseDeviceBatch(const InverseDeviceBatch &) = delete;
	InverseDeviceBatch &operator=(const InverseDeviceBatch &) = delete;
};

#endif /* CUBLAS_INVERSE_DEVICE_FIXTURE_H */
