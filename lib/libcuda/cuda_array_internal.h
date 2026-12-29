/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_ARRAY_INTERNAL_H_
#define CUDA_NATIVE_ARRAY_INTERNAL_H_

#include "cuda_mem_internal.h"

/* Arrays own provider objects without exposing linear device pointers.
 * The array lock covers lookup through the last provider operation. */
struct CUarray_st {
	CUcontext context;
	CUDA_ARRAY3D_DESCRIPTOR desc;
	const cuda_mem_ops *ops;
	void *object;
	size_t bytes;
	CUmipmappedArray parent;
	CUarray next;
};

extern pthread_mutex_t cuda_array_lock;
CUresult cuda_array_lookup_locked(CUarray handle, CUcontext context,
    CUarray *found);
void cuda_array_drop_context(CUcontext context);
#endif
