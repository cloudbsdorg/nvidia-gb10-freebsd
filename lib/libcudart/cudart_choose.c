/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "cudart_internal.h"

/* No visible candidate with readable properties has been selected yet. */
#define NO_DEVICE_SELECTED (-1)

enum match_property {
	MATCH_NAME,
	MATCH_PCI_DOMAIN,
	MATCH_PCI_BUS,
	MATCH_PCI_SLOT,
	MATCH_COMPUTE_MAJOR,
	MATCH_COMPUTE_MINOR,
	MATCH_GLOBAL_MEMORY,
	MATCH_MULTIPROCESSORS,
	MATCH_INTEGRATED,
	MATCH_THREADS_PER_BLOCK,
	MATCH_SHARED_MEMORY,
	MATCH_WARP_SIZE,
	MATCH_PROPERTY_COUNT,
};

struct property_preference {
	CUdevice_attribute attribute;
	uintmax_t desired;
	bool requested;
};

struct match_distance {
	uintmax_t value[MATCH_PROPERTY_COUNT];
};

/* The lexicographic order compares field distances independently, so
 * quantities measured in bytes cannot swamp integer or identity fields. */
static bool
closer_match(const struct match_distance *candidate,
    const struct match_distance *best)
{
	for (size_t i = 0; i < MATCH_PROPERTY_COUNT; i++)
		if (candidate->value[i] != best->value[i])
			return (candidate->value[i] < best->value[i]);
	return (false);
}

static uintmax_t
distance_between(uintmax_t actual, uintmax_t preferred)
{
	return (actual > preferred ? actual - preferred : preferred - actual);
}

static CUresult
measure_device(int device, const struct cudaDeviceProp *prop,
    const struct property_preference *preference,
    struct match_distance *distance)
{
	CUresult result;

	*distance = (struct match_distance){ 0 };
	if (prop->name[0] != '\0') {
		char name[sizeof(prop->name)] = { 0 };

		result = cuDeviceGetName(name, (int)sizeof(name), device);
		if (result != CUDA_SUCCESS)
			return (result);
		distance->value[MATCH_NAME] =
		    strncmp(name, prop->name, sizeof(name)) != 0;
	}
	if (prop->totalGlobalMem != 0) {
		size_t bytes;

		result = cuDeviceTotalMem(&bytes, device);
		if (result != CUDA_SUCCESS)
			return (result);
		distance->value[MATCH_GLOBAL_MEMORY] =
		    distance_between(bytes, prop->totalGlobalMem);
	}
	for (size_t i = 0; i < MATCH_PROPERTY_COUNT; i++) {
		int value;

		if (!preference[i].requested)
			continue;
		result = cuDeviceGetAttribute(&value, preference[i].attribute, device);
		if (result != CUDA_SUCCESS)
			return (result);
		if (value < 0)
			return (CUDA_ERROR_NOT_SUPPORTED);
		distance->value[i] = distance_between((uintmax_t)value,
		    preference[i].desired);
	}
	return (CUDA_SUCCESS);
}

static bool
invalid_preferences(const struct cudaDeviceProp *prop)
{
	return (memchr(prop->name, '\0', sizeof(prop->name)) == NULL ||
	    prop->major < 0 || prop->minor < 0 || prop->multiProcessorCount < 0 ||
	    prop->maxThreadsPerBlock < 0 || prop->warpSize < 0 ||
	    prop->pciDomainID < 0 || prop->pciBusID < 0 || prop->pciDeviceID < 0 ||
	    (prop->integrated != false && prop->integrated != true));
}

/* Whether a byte of the LUID asked for is set: the runtime does not report one. */
static bool
luid_requested(const struct cudaDeviceProp *prop)
{
	for (size_t i = 0; i < sizeof(prop->luid); i++)
		if (prop->luid[i] != 0)
			return (true);
	return (false);
}

static bool
unreported_preferences(const struct cudaDeviceProp *prop)
{
	/* These fields are not populated by cudaGetDeviceProperties. */
	for (size_t i = 0; i < sizeof(prop->maxThreadsDim) /
	    sizeof(prop->maxThreadsDim[0]); i++)
		if (prop->maxThreadsDim[i] != 0 || prop->maxGridSize[i] != 0)
			return (true);
	return (prop->regsPerBlock != 0 || prop->clockRate != 0 ||
	    prop->totalConstMem != 0 || prop->textureAlignment != 0 ||
	    prop->deviceOverlap != 0 || prop->kernelExecTimeoutEnabled != 0 ||
	    prop->canMapHostMemory != 0 || prop->canUseMapHostMemory != 0 ||
	    prop->computeMode != 0 || prop->concurrentKernels != 0 ||
	    prop->ECCEnabled != 0 || luid_requested(prop) ||
	    prop->luidDeviceNodeMask != 0 || prop->luidSameDeviceGroup != 0);
}

cudaError_t
cudaChooseDevice(int *device, const struct cudaDeviceProp *prop)
{
	struct match_distance best = { 0 }, current;
	int count, selected = NO_DEVICE_SELECTED;
	cudaError_t status;
	CUresult result;
	bool pci_requested, compute_requested;

	if (device == NULL || prop == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "device selection needs an output pointer and desired properties"));
	if (invalid_preferences(prop))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the desired name or numeric device properties are invalid"));
	if (unreported_preferences(prop))
		return (cudart_fail(cudaErrorNotSupported,
		    "the runtime does not report one of the requested device properties"));

	status = cudart_device_count(&count);
	if (status != cudaSuccess)
		return (status);
	if (count == 0)
		return (cudart_fail(cudaErrorNoDevice,
		    "the driver exposes no device to this process"));

	/* Zero fields are unspecified unless another field selects the PCI
	 * address or compute version. In those groups zero is meaningful. */
	pci_requested = prop->pciDomainID != 0 || prop->pciBusID != 0 ||
	    prop->pciDeviceID != 0;
	compute_requested = prop->major != 0 || prop->minor != 0;
	const struct property_preference preferences[MATCH_PROPERTY_COUNT] = {
		[MATCH_PCI_DOMAIN] = {
			.attribute = CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID,
			.desired = prop->pciDomainID,
			.requested = pci_requested,
		},
		[MATCH_PCI_BUS] = {
			.attribute = CU_DEVICE_ATTRIBUTE_PCI_BUS_ID,
			.desired = prop->pciBusID,
			.requested = pci_requested,
		},
		[MATCH_PCI_SLOT] = {
			.attribute = CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
			.desired = prop->pciDeviceID,
			.requested = pci_requested,
		},
		[MATCH_COMPUTE_MAJOR] = {
			.attribute = CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,
			.desired = prop->major,
			.requested = compute_requested,
		},
		[MATCH_COMPUTE_MINOR] = {
			.attribute = CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR,
			.desired = prop->minor,
			.requested = compute_requested,
		},
		[MATCH_MULTIPROCESSORS] = {
			.attribute = CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT,
			.desired = prop->multiProcessorCount,
			.requested = prop->multiProcessorCount != 0,
		},
		[MATCH_INTEGRATED] = {
			.attribute = CU_DEVICE_ATTRIBUTE_INTEGRATED,
			.desired = prop->integrated,
			.requested = prop->integrated != false,
		},
		[MATCH_THREADS_PER_BLOCK] = {
			.attribute = CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK,
			.desired = prop->maxThreadsPerBlock,
			.requested = prop->maxThreadsPerBlock != 0,
		},
		[MATCH_SHARED_MEMORY] = {
			.attribute = CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
			.desired = prop->sharedMemPerBlock,
			.requested = prop->sharedMemPerBlock != 0,
		},
		[MATCH_WARP_SIZE] = {
			.attribute = CU_DEVICE_ATTRIBUTE_WARP_SIZE,
			.desired = prop->warpSize,
			.requested = prop->warpSize != 0,
		},
	};
	for (int ordinal = 0; ordinal < count; ordinal++) {
		result = measure_device(ordinal, prop, preferences, &current);
		if (result == CUDA_ERROR_NOT_SUPPORTED)
			continue;
		if (result != CUDA_SUCCESS)
			return (cudart_driver_fail(result,
			    "the driver could not describe a candidate device"));
		if (selected == NO_DEVICE_SELECTED || closer_match(&current, &best)) {
			selected = ordinal;
			best = current;
		}
	}
	if (selected == NO_DEVICE_SELECTED)
		return (cudart_fail(cudaErrorNotSupported,
		    "no visible device reported all of the requested properties"));
	*device = selected;
	return (cudaSuccess);
}
