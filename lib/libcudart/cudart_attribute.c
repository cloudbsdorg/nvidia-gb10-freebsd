/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The questions about a device that are not its properties: one attribute
 * (cudaDeviceGetAttribute), the flags of a thread's device and the memory of
 * the device.  An attribute of the driver is asked of the driver; an
 * attribute that is a limit of every launch (the axes of a block and of a
 * grid) is the limit the driver enforces, named here once.
 */
#include <pthread.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

#include "cudart_internal.h"

/* The limits of the axes of a launch.  They are the limits of the CUDA
 * Driver API, the ones libcuda refuses a launch over. */
#define BLOCK_DIM_XY_MAX 1024
#define BLOCK_DIM_Z_MAX 64
#define GRID_DIM_X_MAX 0x7fffffff
#define GRID_DIM_YZ_MAX 65535

/* Where the value of an attribute comes from. */
enum attribute_source {
	SOURCE_DRIVER,		/* asked of the driver */
	SOURCE_LIMIT		/* a limit of every launch */
};

struct attribute_row {
	enum cudaDeviceAttr attribute;
	enum attribute_source source;
	CUdevice_attribute driver;	/* SOURCE_DRIVER */
	int limit;			/* SOURCE_LIMIT */
};

static const struct attribute_row attributes[] = {
	{ cudaDevAttrMaxThreadsPerBlock, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 0 },
	{ cudaDevAttrMaxBlockDimX, SOURCE_LIMIT, 0, BLOCK_DIM_XY_MAX },
	{ cudaDevAttrMaxBlockDimY, SOURCE_LIMIT, 0, BLOCK_DIM_XY_MAX },
	{ cudaDevAttrMaxBlockDimZ, SOURCE_LIMIT, 0, BLOCK_DIM_Z_MAX },
	{ cudaDevAttrMaxGridDimX, SOURCE_LIMIT, 0, GRID_DIM_X_MAX },
	{ cudaDevAttrMaxGridDimY, SOURCE_LIMIT, 0, GRID_DIM_YZ_MAX },
	{ cudaDevAttrMaxGridDimZ, SOURCE_LIMIT, 0, GRID_DIM_YZ_MAX },
	{ cudaDevAttrMaxSharedMemoryPerBlock, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, 0 },
	{ cudaDevAttrWarpSize, SOURCE_DRIVER, CU_DEVICE_ATTRIBUTE_WARP_SIZE, 0 },
	{ cudaDevAttrMultiProcessorCount, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 0 },
	{ cudaDevAttrIntegrated, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_INTEGRATED, 0 },
	{ cudaDevAttrPciBusId, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, 0 },
	{ cudaDevAttrPciDeviceId, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, 0 },
	{ cudaDevAttrPciDomainId, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 0 },
	{ cudaDevAttrComputeCapabilityMajor, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 0 },
	{ cudaDevAttrComputeCapabilityMinor, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 0 },
	{ cudaDevAttrCooperativeLaunch, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 0 },
	{ cudaDevAttrMaxSharedMemoryPerBlockOptin, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN, 0 },
	{ cudaDevAttrVirtualMemoryManagementSupported, SOURCE_DRIVER,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, 0 }
};

/* Time: O(attributes); Space: O(1). */
static const struct attribute_row *
attribute_find(int attribute)
{
	size_t i;

	for (i = 0; i < sizeof(attributes) / sizeof(attributes[0]); i++)
		if ((int)attributes[i].attribute == attribute)
			return (&attributes[i]);
	return (NULL);
}

cudaError_t
cudaDeviceGetAttribute(int *value, enum cudaDeviceAttr attr, int device)
{
	const struct attribute_row *row;
	char reason[96];
	cudaError_t status;
	CUresult result;
	int count = 0, found = 0;

	if (value == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the attribute output pointer is null"));
	if ((int)attr <= 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the attribute is not one of the reference"));
	status = cudart_device_count(&count);
	if (status != cudaSuccess)
		return (status);
	if (device < 0 || device >= count)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the device ordinal is outside the devices the driver exposes"));
	row = attribute_find((int)attr);
	if (row == NULL) {
		(void)snprintf(reason, sizeof(reason),
		    "the runtime does not report attribute %d", (int)attr);
		return (cudart_fail(cudaErrorNotSupported, reason));
	}
	if (row->source == SOURCE_LIMIT) {
		*value = row->limit;
		return (cudaSuccess);
	}
	result = cuDeviceGetAttribute(&found, row->driver, device);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver did not report the attribute of the device"));
	*value = found;
	return (cudaSuccess);
}

cudaError_t
cudaDeviceGetByPCIBusId(int *device, const char *pciBusId)
{
	cudaError_t status;
	CUresult result;

	if (device == NULL || pciBusId == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the PCI lookup needs a device output and a PCI address"));
	/* Runtime short forms omit either the domain or the function. */
	if (strchr(pciBusId, '.') == NULL &&
	    strchr(pciBusId, ':') == strrchr(pciBusId, ':'))
		return (cudart_fail(cudaErrorInvalidValue,
		    "include a PCI domain or function in the address"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cuDeviceGetByPCIBusId == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver does not export PCI device lookup"));
	result = cuDeviceGetByPCIBusId(device, pciBusId);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not find the device by PCI address"));
	return (cudaSuccess);
}

cudaError_t
cudaDeviceGetPCIBusId(char *pciBusId, int len, int device)
{
	cudaError_t status;
	CUresult result;

	if (pciBusId == NULL || len <= 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the PCI address output buffer is missing or empty"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cuDeviceGetPCIBusId == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver does not export PCI device addresses"));
	result = cuDeviceGetPCIBusId(pciBusId, len, device);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not return the device's PCI address"));
	return (cudaSuccess);
}

/* The flags a thread's device was given: what cudaSetDeviceFlags records
 * for each device. */
static unsigned int device_flags[CUDART_MAX_DEVICES];
static pthread_mutex_t flags_lock = PTHREAD_MUTEX_INITIALIZER;

#define DEVICE_SCHEDULE_MASK 0x07U
#define DEVICE_FLAGS_KNOWN						\
	((unsigned int)(cudaDeviceScheduleAuto | cudaDeviceScheduleSpin |	\
	cudaDeviceScheduleYield | cudaDeviceScheduleBlockingSync |	\
	cudaDeviceMapHost | cudaDeviceLmemResizeToMax))

cudaError_t
cudaSetDeviceFlags(unsigned int flags)
{
	unsigned int schedule = flags & DEVICE_SCHEDULE_MASK;
	cudaError_t status;
	int device = 0;

	if ((flags & ~DEVICE_FLAGS_KNOWN) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the device flags are not ones the runtime knows"));
	/* One way of waiting at most: auto, spin, yield or blocking. */
	if (schedule != cudaDeviceScheduleAuto &&
	    schedule != cudaDeviceScheduleSpin &&
	    schedule != cudaDeviceScheduleYield &&
	    schedule != cudaDeviceScheduleBlockingSync)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the device flags name more than one schedule"));
	status = cudaGetDevice(&device);
	if (status != cudaSuccess)
		return (status);
	if (device >= CUDART_MAX_DEVICES)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the runtime keeps the flags of no more devices than "
		    "it holds state for"));
	pthread_mutex_lock(&flags_lock);
	device_flags[device] = flags;
	pthread_mutex_unlock(&flags_lock);
	return (cudaSuccess);
}

cudaError_t
cudaGetDeviceFlags(unsigned int *flags)
{
	cudaError_t status;
	int device = 0;

	if (flags == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the flags output pointer is null"));
	status = cudaGetDevice(&device);
	if (status != cudaSuccess)
		return (status);
	if (device >= CUDART_MAX_DEVICES)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the runtime keeps the flags of no more devices than "
		    "it holds state for"));
	pthread_mutex_lock(&flags_lock);
	*flags = device_flags[device];
	pthread_mutex_unlock(&flags_lock);
	return (cudaSuccess);
}

/* The reset puts the flags of the device back to their default. */
void
cudart_device_flags_reset(int device)
{
	if (device < 0 || device >= CUDART_MAX_DEVICES)
		return;
	pthread_mutex_lock(&flags_lock);
	device_flags[device] = cudaDeviceScheduleAuto;
	pthread_mutex_unlock(&flags_lock);
}

cudaError_t
cudaMemGetInfo(size_t *free, size_t *total)
{
	size_t free_bytes = 0, total_bytes = 0;
	cudaError_t status;
	CUresult result;

	if (free == NULL || total == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the memory output pointer is null"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	result = cuMemGetInfo(&free_bytes, &total_bytes);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver did not report the memory of the device"));
	*free = free_bytes;
	*total = total_bytes;
	return (cudaSuccess);
}
