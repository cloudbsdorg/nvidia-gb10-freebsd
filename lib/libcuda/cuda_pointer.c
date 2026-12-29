/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The questions about a pointer: which allocation holds it, whose it is and
 * what it is made of.  The registry knows every allocation of every
 * context, so a question needs no current context, only an initialized
 * library.  A pointer that no allocation holds is an invalid value.
 */
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_pointer_internal.h"

/* The bytes from the start of the range the pointer was named by. */
static uint64_t
offset_of(const cuda_pointer_info *info, uint64_t address)
{
	return (address - info->base);
}

/* The device address of the byte the pointer names, or 0. */
static CUdeviceptr
device_address(const cuda_pointer_info *info, uint64_t address)
{
	if (info->device_base == 0)
		return (0);
	return (info->device_base + offset_of(info, address));
}

/* The host address of the byte the pointer names, or null. */
static void *
host_address(const cuda_pointer_info *info, uint64_t address)
{
	if (!info->host)
		return (NULL);
	return ((void *)(uintptr_t)(info->host_base + offset_of(info, address)));
}

/* The attributes that name a range or a size of it: 1 stored, 0 not these. */
static int
store_range(const cuda_pointer_info *info, CUpointer_attribute attribute,
    void *data)
{
	switch (attribute) {
	case CU_POINTER_ATTRIBUTE_BUFFER_ID:
		/* The same for every address of the memory: its device
		 * address when it has one, else its host address. */
		*(unsigned long long *)data = info->device_base != 0 ?
		    info->device_base : info->host_base;
		return (1);
	case CU_POINTER_ATTRIBUTE_RANGE_START_ADDR:
	case CU_POINTER_ATTRIBUTE_MAPPING_BASE_ADDR:
		*(CUdeviceptr *)data = info->base;
		return (1);
	case CU_POINTER_ATTRIBUTE_RANGE_SIZE:
	case CU_POINTER_ATTRIBUTE_MAPPING_SIZE:
		*(size_t *)data = info->bytes;
		return (1);
	default:
		return (0);
	}
}

/* The attributes that are a fact about the allocation: 1 stored, 0 not these. */
static int
store_fact(const cuda_pointer_info *info, CUpointer_attribute attribute,
    void *data)
{
	switch (attribute) {
	case CU_POINTER_ATTRIBUTE_CONTEXT:
		*(CUcontext *)data = info->context;
		return (1);
	case CU_POINTER_ATTRIBUTE_MEMORY_TYPE:
		*(unsigned int *)data = info->host ? CU_MEMORYTYPE_HOST :
		    CU_MEMORYTYPE_DEVICE;
		return (1);
	case CU_POINTER_ATTRIBUTE_SYNC_MEMOPS:
		*(unsigned int *)data = (unsigned int)info->sync_memops;
		return (1);
	case CU_POINTER_ATTRIBUTE_IS_MANAGED:
	case CU_POINTER_ATTRIBUTE_IS_LEGACY_CUDA_IPC_CAPABLE:
	case CU_POINTER_ATTRIBUTE_IS_GPU_DIRECT_RDMA_CAPABLE:
		*(int *)data = 0;
		return (1);
	case CU_POINTER_ATTRIBUTE_MAPPED:
		*(int *)data = info->device_mapped;
		return (1);
	case CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL:
		*(int *)data = info->ordinal;
		return (1);
	case CU_POINTER_ATTRIBUTE_ACCESS_FLAGS:
		*(unsigned int *)data = info->access;
		return (1);
	default:
		return (0);
	}
}

/* Store one attribute.  The type of what data points to is the one of the
 * public reference for each attribute. */
static CUresult
attribute_store(const cuda_pointer_info *info, uint64_t address,
    CUpointer_attribute attribute, void *data)
{
	if (attribute == CU_POINTER_ATTRIBUTE_DEVICE_POINTER) {
		*(CUdeviceptr *)data = device_address(info, address);
		return (CUDA_SUCCESS);
	}
	if (attribute == CU_POINTER_ATTRIBUTE_HOST_POINTER) {
		*(void **)data = host_address(info, address);
		return (CUDA_SUCCESS);
	}
	if (store_fact(info, attribute, data) || store_range(info, attribute, data))
		return (CUDA_SUCCESS);
	if (attribute < CU_POINTER_ATTRIBUTE_CONTEXT ||
	    attribute > CU_POINTER_ATTRIBUTE_MEMORY_BLOCK_ID) {
		cuda_reason_set("the pointer attribute is not one of the "
		    "CUpointer_attribute values");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	cuda_reason_set("this pointer attribute is not implemented: there is no "
	    "peer-to-peer token, memory pool, handle sharing or memory block "
	    "behind a pointer of this library");
	return (CUDA_ERROR_NOT_SUPPORTED);
}

CUresult
cuPointerSetAttribute(const void *value, CUpointer_attribute attribute,
    CUdeviceptr ptr)
{
	CUresult result = cuda_registry_result();
	unsigned int enabled;

	if (result != CUDA_SUCCESS)
		return (result);
	if (value == NULL || attribute != CU_POINTER_ATTRIBUTE_SYNC_MEMOPS)
		return (CUDA_ERROR_INVALID_VALUE);
	enabled = *(const unsigned int *)value;
	if (enabled > 1)
		return (CUDA_ERROR_INVALID_VALUE);
	return (cuda_registry_sync_memops(ptr, (int)enabled));
}

CUresult
cuPointerGetAttribute(void *data, CUpointer_attribute attribute, CUdeviceptr ptr)
{
	cuda_pointer_info info;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (data == NULL) {
		cuda_reason_set("the attribute output pointer is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (!cuda_registry_describe(ptr, &info)) {
		cuda_reason_set("no allocation of this library holds this "
		    "pointer");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (attribute_store(&info, ptr, attribute, data));
}

CUresult
cuPointerGetAttributes(unsigned int numAttributes,
    CUpointer_attribute *attributes, void **data, CUdeviceptr ptr)
{
	CUresult result = cuda_registry_result(), first = CUDA_SUCCESS, one;
	cuda_pointer_info info;
	unsigned int i, first_index = 0;

	if (result != CUDA_SUCCESS)
		return (result);
	if (numAttributes == 0 || attributes == NULL || data == NULL) {
		cuda_reason_set("the attribute list is empty or null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (!cuda_registry_describe(ptr, &info)) {
		cuda_reason_set("no allocation of this library holds this "
		    "pointer");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	/* Every attribute that can be answered is, and the first failure is
	 * the result. */
	for (i = 0; i < numAttributes; i++) {
		if (data[i] == NULL) {
			cuda_reason_set("an attribute output pointer is null");
			one = CUDA_ERROR_INVALID_VALUE;
		} else
			one = attribute_store(&info, ptr, attributes[i],
			    data[i]);
		if (first == CUDA_SUCCESS && one != CUDA_SUCCESS) {
			first = one;
			first_index = i;
		}
	}
	/* The reason is the one of the first failure, not of the last. */
	if (first != CUDA_SUCCESS) {
		if (data[first_index] == NULL)
			cuda_reason_set("an attribute output pointer is null");
		else
			(void)attribute_store(&info, ptr,
			    attributes[first_index], data[first_index]);
	}
	return (first);
}
