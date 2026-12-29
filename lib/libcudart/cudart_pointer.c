/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the runtime tells of a pointer: the driver knows every allocation of
 * the library, so the questions are the driver's.  A pointer the driver does
 * not know is not an error here: it is memory the program holds itself, and
 * the answer says so.
 */
#include <stddef.h>
#include <stdint.h>

#include "cudart_internal.h"

/* The attributes asked of the driver, in this order. */
#define POINTER_ATTRIBUTES	5

cudaError_t
cudaPointerGetAttributes(struct cudaPointerAttributes *attributes,
    const void *ptr)
{
	CUpointer_attribute list[POINTER_ATTRIBUTES] = {
		CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
		CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL,
		CU_POINTER_ATTRIBUTE_DEVICE_POINTER,
		CU_POINTER_ATTRIBUTE_HOST_POINTER,
		CU_POINTER_ATTRIBUTE_ACCESS_FLAGS
	};
	unsigned int type = 0, access = CU_MEM_ACCESS_FLAGS_PROT_NONE;
	int ordinal = 0;
	CUdeviceptr device = 0;
	void *host = NULL;
	void *data[POINTER_ATTRIBUTES] = {
		&type, &ordinal, &device, &host, &access
	};
	cudaError_t status;
	CUresult result;

	if (attributes == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the attributes output pointer is null"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	result = cuPointerGetAttributes(POINTER_ATTRIBUTES, list, data,
	    (CUdeviceptr)(uintptr_t)ptr);
	if (result == CUDA_ERROR_INVALID_VALUE) {
		/* The driver knows no allocation that holds the pointer. */
		attributes->type = cudaMemoryTypeUnregistered;
		attributes->device = cudaInvalidDeviceId;
		attributes->devicePointer = NULL;
		/* Memory the program holds is reached by its own address. */
		attributes->hostPointer = (void *)(uintptr_t)ptr;
		return (cudaSuccess);
	}
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "describe the pointer"));
	attributes->type = type == CU_MEMORYTYPE_HOST ? cudaMemoryTypeHost :
	    cudaMemoryTypeDevice;
	attributes->device = ordinal;
	/* Native device mappings are local to their owning device. */
	if (ordinal != cudart_selected_device_ordinal() ||
	    access == CU_MEM_ACCESS_FLAGS_PROT_NONE)
		device = 0;
	attributes->devicePointer = (void *)(uintptr_t)device;
	attributes->hostPointer = host;
	return (cudaSuccess);
}
