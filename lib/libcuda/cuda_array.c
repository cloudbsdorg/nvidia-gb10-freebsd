/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Ordinary CUDA arrays backed by private provider allocations.
 */
#include <stdlib.h>

#include "cuda_array_internal.h"

pthread_mutex_t cuda_array_lock = PTHREAD_MUTEX_INITIALIZER;
static CUarray arrays;

static size_t
channel_bytes(CUarray_format format)
{
	switch (format) {
	case CU_AD_FORMAT_UNSIGNED_INT8:
	case CU_AD_FORMAT_SIGNED_INT8:
		return (sizeof(uint8_t));
	case CU_AD_FORMAT_UNSIGNED_INT16:
	case CU_AD_FORMAT_SIGNED_INT16:
	case CU_AD_FORMAT_HALF:
		return (sizeof(uint16_t));
	case CU_AD_FORMAT_UNSIGNED_INT32:
	case CU_AD_FORMAT_SIGNED_INT32:
	case CU_AD_FORMAT_FLOAT:
		return (sizeof(uint32_t));
	default:
		return (0);
	}
}

static CUresult
array_size(const CUDA_ARRAY3D_DESCRIPTOR *desc, size_t *bytes)
{
	size_t size = channel_bytes(desc->Format);
	size_t rows = desc->Height == 0 ? 1 : desc->Height;
	size_t layers = desc->Depth == 0 ? 1 : desc->Depth;
	enum { SINGLE = 1, PAIR = 2, QUAD = 4 };

	if (desc->Flags != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	if (size == 0 || desc->Width == 0 ||
	    (desc->Height == 0 && desc->Depth != 0))
		return (CUDA_ERROR_INVALID_VALUE);
	if (desc->NumChannels != SINGLE && desc->NumChannels != PAIR &&
	    desc->NumChannels != QUAD)
		return (CUDA_ERROR_INVALID_VALUE);
	size *= desc->NumChannels;
	if (__builtin_mul_overflow(size, desc->Width, &size) ||
	    __builtin_mul_overflow(size, rows, &size) ||
	    __builtin_mul_overflow(size, layers, bytes))
		return (CUDA_ERROR_INVALID_VALUE);
	return (CUDA_SUCCESS);
}

static CUresult
create_locked(CUarray *out, const CUDA_ARRAY3D_DESCRIPTOR *desc)
{
	CUcontext context = cuda_current_context();
	const cuda_mem_ops *ops = cuda_mem_backend(context);
	CUarray array;
	uint64_t address;
	size_t bytes;
	CUresult result;

	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (ops == NULL)
		return (CUDA_ERROR_NOT_SUPPORTED);
	result = array_size(desc, &bytes);
	if (result != CUDA_SUCCESS)
		return (result);
	array = calloc(1, sizeof(*array));
	if (array == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	result = ops->device_alloc(context->provider_context, bytes,
	    &array->object, &address);
	if (result != CUDA_SUCCESS) {
		free(array);
		return (result);
	}
	array->context = context;
	array->desc = *desc;
	array->ops = ops;
	array->bytes = bytes;
	array->next = arrays;
	arrays = array;
	*out = array;
	return (CUDA_SUCCESS);
}

CUresult
cuArray3DCreate(CUarray *out, const CUDA_ARRAY3D_DESCRIPTOR *desc)
{
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	if (out == NULL || desc == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	old = cuda_mem_cancel_off();
	pthread_mutex_lock(&cuda_array_lock);
	result = create_locked(out, desc);
	pthread_mutex_unlock(&cuda_array_lock);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuArrayCreate(CUarray *out, const CUDA_ARRAY_DESCRIPTOR *desc)
{
	CUDA_ARRAY3D_DESCRIPTOR flat = { 0 };

	if (desc == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	flat.Width = desc->Width;
	flat.Height = desc->Height;
	flat.Format = desc->Format;
	flat.NumChannels = desc->NumChannels;
	return (cuArray3DCreate(out, &flat));
}

static CUarray *
array_link(CUarray handle)
{
	CUarray *link;

	for (link = &arrays; *link != NULL; link = &(*link)->next)
		if (*link == handle)
			break;
	return (link);
}

CUresult
cuda_array_lookup_locked(CUarray handle, CUcontext context, CUarray *found)
{
	CUarray array = *array_link(handle);

	if (array == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	if (array->context != context)
		return (CUDA_ERROR_INVALID_CONTEXT);
	*found = array;
	return (CUDA_SUCCESS);
}

CUresult
cuArrayGetDescriptor(CUDA_ARRAY_DESCRIPTOR *desc, CUarray handle)
{
	CUarray array;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (desc == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_array_lock);
	result = cuda_array_lookup_locked(handle, cuda_current_context(), &array);
	if (result == CUDA_SUCCESS && array->desc.Depth != 0)
		result = CUDA_ERROR_INVALID_VALUE;
	if (result == CUDA_SUCCESS) {
		desc->Width = array->desc.Width;
		desc->Height = array->desc.Height;
		desc->Format = array->desc.Format;
		desc->NumChannels = array->desc.NumChannels;
	}
	pthread_mutex_unlock(&cuda_array_lock);
	return (result);
}

static CUresult
remove_array(CUarray *link)
{
	CUarray array = *link;
	CUresult result;

	*link = array->next;
	result = array->ops->device_free(array->object);
	free(array);
	return (result);
}

CUresult
cuArrayDestroy(CUarray handle)
{
	CUarray *link;
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	old = cuda_mem_cancel_off();
	pthread_mutex_lock(&cuda_array_lock);
	link = array_link(handle);
	if (*link == NULL || (*link)->parent != NULL)
		result = CUDA_ERROR_INVALID_HANDLE;
	else if ((*link)->context != cuda_current_context())
		result = CUDA_ERROR_INVALID_CONTEXT;
	else
		result = remove_array(link);
	pthread_mutex_unlock(&cuda_array_lock);
	cuda_mem_cancel_restore(old);
	return (result);
}


/* Each level is a normal array owned by its mipmap. The array lock
 * protects both lists, including rollback of partially built levels. */
struct CUmipmappedArray_st {
	CUcontext context;
	CUmipmappedArray next;
	unsigned int count;
	CUarray levels[];
};

static CUmipmappedArray mipmaps;

static size_t
smaller(size_t extent)
{
	return (extent > 1 ? extent / 2 : extent);
}

static unsigned int
level_count(const CUDA_ARRAY3D_DESCRIPTOR *desc, unsigned int requested)
{
	size_t longest = desc->Width;
	unsigned int levels = 1;

	if (desc->Height > longest)
		longest = desc->Height;
	if (desc->Depth > longest)
		longest = desc->Depth;
	while (longest > 1 && levels < requested) {
		longest = smaller(longest);
		levels++;
	}
	return (levels);
}

static CUresult
free_levels(CUmipmappedArray mip)
{
	CUresult result = CUDA_SUCCESS;

	while (mip->count != 0) {
		CUarray array = mip->levels[--mip->count];
		CUresult one = remove_array(array_link(array));

		if (result == CUDA_SUCCESS)
			result = one;
	}
	free(mip);
	return (result);
}

static CUresult
create_levels(CUmipmappedArray *out, CUDA_ARRAY3D_DESCRIPTOR desc,
    unsigned int requested)
{
	unsigned int levels = level_count(&desc, requested);
	CUmipmappedArray mip;
	CUresult result;

	/* level_count is bounded by the bit width of size_t. */
	mip = calloc(1, sizeof(*mip) + levels * sizeof(*mip->levels));
	if (mip == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	while (mip->count < levels) {
		CUarray level;

		result = create_locked(&level, &desc);
		if (result != CUDA_SUCCESS) {
			(void)free_levels(mip);
			return (result);
		}
		level->parent = mip;
		mip->levels[mip->count++] = level;
		desc.Width = smaller(desc.Width);
		desc.Height = smaller(desc.Height);
		desc.Depth = smaller(desc.Depth);
	}
	mip->context = mip->levels[0]->context;
	mip->next = mipmaps;
	mipmaps = mip;
	*out = mip;
	return (CUDA_SUCCESS);
}

CUresult
cuMipmappedArrayCreate(CUmipmappedArray *out,
    const CUDA_ARRAY3D_DESCRIPTOR *desc, unsigned int levels)
{
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	if (out == NULL || desc == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	old = cuda_mem_cancel_off();
	pthread_mutex_lock(&cuda_array_lock);
	result = create_levels(out, *desc, levels);
	pthread_mutex_unlock(&cuda_array_lock);
	cuda_mem_cancel_restore(old);
	return (result);
}

static CUresult
find_mipmap(CUmipmappedArray mip, CUmipmappedArray **found)
{
	CUmipmappedArray *link;

	for (link = &mipmaps; *link != NULL; link = &(*link)->next) {
		if (*link != mip)
			continue;
		if (mip->context != cuda_current_context())
			return (CUDA_ERROR_INVALID_CONTEXT);
		*found = link;
		return (CUDA_SUCCESS);
	}
	return (CUDA_ERROR_INVALID_HANDLE);
}

CUresult
cuMipmappedArrayGetLevel(CUarray *out, CUmipmappedArray mip, unsigned int level)
{
	CUmipmappedArray *link;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (out == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_array_lock);
	result = find_mipmap(mip, &link);
	if (result == CUDA_SUCCESS) {
		if (level >= (*link)->count)
			result = CUDA_ERROR_INVALID_VALUE;
		else
			*out = (*link)->levels[level];
	}
	pthread_mutex_unlock(&cuda_array_lock);
	return (result);
}

CUresult
cuMipmappedArrayDestroy(CUmipmappedArray mip)
{
	CUmipmappedArray *link;
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	old = cuda_mem_cancel_off();
	pthread_mutex_lock(&cuda_array_lock);
	result = find_mipmap(mip, &link);
	if (result == CUDA_SUCCESS) {
		*link = mip->next;
		result = free_levels(mip);
	}
	pthread_mutex_unlock(&cuda_array_lock);
	cuda_mem_cancel_restore(old);
	return (result);
}

static void
drop_mipmaps(CUcontext context)
{
	CUmipmappedArray *link = &mipmaps;

	while (*link != NULL) {
		CUmipmappedArray mip = *link;

		if (mip->context == context) {
			*link = mip->next;
			(void)free_levels(mip);
		} else
			link = &mip->next;
	}
}

void
cuda_array_drop_context(CUcontext context)
{
	CUarray *link = &arrays;

	pthread_mutex_lock(&cuda_array_lock);
	drop_mipmaps(context);
	while (*link != NULL) {
		if ((*link)->context == context)
			(void)remove_array(link);
		else
			link = &(*link)->next;
	}
	pthread_mutex_unlock(&cuda_array_lock);
}
