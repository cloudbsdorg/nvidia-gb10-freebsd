/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The launches and the kernels of the runtime.  A launch is answered from
 * the registration contract: the host stub a launch names is looked up in
 * the table the registration filled, the module of its fat binary is loaded
 * by the driver on the first launch, and the kernel runs through
 * cuLaunchKernel.  The driver runs a launch to its end before it returns.
 * The queries about a kernel (attributes, occupancy) need driver calls that
 * libcuda does not have yet and say so.
 */
#include <limits.h>
#include <stddef.h>
#include <string.h>

#include "cudart_internal.h"

/* The limits of a launch on its axes, the ones the driver API documents. */
#define GRID_X_MAX 0x7fffffffU
#define GRID_YZ_MAX 65535U
#define BLOCK_XY_MAX 1024U
#define BLOCK_Z_MAX 64U

/* The lookup of a query about a kernel: the kernel the host stub names. */
static cudaError_t
kernel_lookup(const void *func, const char **name)
{
	const char *found = cudart_kernel_lookup(func);

	if (found == NULL)
		return (cudart_fail(cudaErrorInvalidDeviceFunction,
		    "the host stub names no registered kernel; the runtime cannot "
		    "launch it"));
	*name = found;
	return (cudaSuccess);
}

/* The configuration of a launch: no axis is zero, none is over its limit,
 * the block holds no more threads than the device allows a block. */
static cudaError_t
config_check(dim3 grid, dim3 block, size_t shared_mem, int device)
{
	unsigned long long threads;
	int limit = 0;

	if (grid.x == 0 || grid.y == 0 || grid.z == 0 || block.x == 0 ||
	    block.y == 0 || block.z == 0)
		return (cudart_fail(cudaErrorInvalidConfiguration,
		    "an axis of the grid or of the block is zero"));
	if (grid.x > GRID_X_MAX || grid.y > GRID_YZ_MAX ||
	    grid.z > GRID_YZ_MAX)
		return (cudart_fail(cudaErrorInvalidConfiguration,
		    "an axis of the grid is over the limit of the axis"));
	if (block.x > BLOCK_XY_MAX || block.y > BLOCK_XY_MAX ||
	    block.z > BLOCK_Z_MAX)
		return (cudart_fail(cudaErrorInvalidConfiguration,
		    "an axis of the block is over the limit of the axis"));
	if (shared_mem > UINT_MAX)
		return (cudart_fail(cudaErrorInvalidConfiguration,
		    "the dynamic shared memory is larger than any device holds"));
	threads = (unsigned long long)block.x * block.y * block.z;
	if (cuDeviceGetAttribute(&limit,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, device) == CUDA_SUCCESS &&
	    limit > 0 && threads > (unsigned long long)limit)
		return (cudart_fail(cudaErrorInvalidConfiguration,
		    "the block holds more threads than the device allows a "
		    "block"));
	return (cudaSuccess);
}

static cudaError_t
launch_kernel(const void *func, dim3 gridDim, dim3 blockDim, void **args,
    size_t sharedMem, cudaStream_t stream)
{
	CUfunction function = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	if (stream != NULL)
		return (cudart_fail(cudaErrorInvalidResourceHandle,
		    "the runtime holds no stream of its own; only the default "
		    "stream exists"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(&device);
	if (status != cudaSuccess)
		return (status);
	status = config_check(gridDim, blockDim, sharedMem, device);
	if (status != cudaSuccess)
		return (status);
	status = cudart_kernel_function(func, device, &function);
	if (status != cudaSuccess)
		return (status);
	/* The array of the arguments may be null for a kernel that takes
	 * none; the driver checks it against the parameters of the kernel. */
	result = cuLaunchKernel(function, gridDim.x, gridDim.y, gridDim.z,
	    blockDim.x, blockDim.y, blockDim.z, (unsigned int)sharedMem, NULL,
	    args, NULL);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver refused or failed the launch"));
	return (cudaSuccess);
}

cudaError_t
cudaLaunchKernel(const void *func, dim3 gridDim, dim3 blockDim, void **args,
    size_t sharedMem, cudaStream_t stream)
{
	cudaError_t status;

	status = launch_kernel(func, gridDim, blockDim, args, sharedMem,
	    stream);
	cudart_trace_launch((int)status);
	return (status);
}

cudaError_t
cudaFuncGetAttributes(struct cudaFuncAttributes *attr, const void *func)
{
	const char *name = NULL;
	cudaError_t result;
	cudaError_t ready;

	if (attr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the attributes output pointer is null"));
	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	result = kernel_lookup(func, &name);
	if (result != cudaSuccess)
		return (result);
	(void)name;
	return (cudart_fail(cudaErrorNotSupported,
	    "libcuda has no cuFuncGetAttribute yet; the runtime cannot "
	    "describe the kernel"));
}

cudaError_t
cudaFuncSetAttribute(const void *func, enum cudaFuncAttribute attr,
    int value)
{
	const char *name = NULL;
	cudaError_t result;
	cudaError_t ready;

	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	switch (attr) {
	case cudaFuncAttributeMaxDynamicSharedMemorySize:
	case cudaFuncAttributePreferredSharedMemoryCarveout:
		break;
	default:
		return (cudart_fail(cudaErrorInvalidValue,
		    "the function attribute is not one the runtime knows"));
	}
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	result = kernel_lookup(func, &name);
	if (result != cudaSuccess)
		return (result);
	(void)name;
	(void)value;
	return (cudart_fail(cudaErrorNotSupported,
	    "libcuda has no cuFuncSetAttribute yet; the runtime cannot set an "
	    "attribute of the kernel"));
}

cudaError_t
cudaOccupancyMaxActiveBlocksPerMultiprocessor(int *numBlocks,
    const void *func, int blockSize, size_t dynamicSMemSize)
{
	const char *name = NULL;
	cudaError_t result;
	cudaError_t ready;

	if (numBlocks == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the block count output pointer is null"));
	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	result = kernel_lookup(func, &name);
	if (result != cudaSuccess)
		return (result);
	(void)name;
	(void)blockSize;
	(void)dynamicSMemSize;
	return (cudart_fail(cudaErrorNotSupported,
	    "libcuda has no cuOccupancyMaxActiveBlocksPerMultiprocessor yet; "
	    "the runtime cannot compute the occupancy of the kernel"));
}

cudaError_t
cudaOccupancyMaxPotentialBlockSize(int *minGridSize, int *blockSize,
    const void *func, size_t dynamicSMemSize)
{
	const char *name = NULL;
	cudaError_t result;
	cudaError_t ready;

	if (minGridSize == NULL || blockSize == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the output pointer of the block size is null"));
	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	result = kernel_lookup(func, &name);
	if (result != cudaSuccess)
		return (result);
	(void)name;
	(void)dynamicSMemSize;
	return (cudart_fail(cudaErrorNotSupported,
	    "libcuda has no cuOccupancyMaxPotentialBlockSize yet; the runtime "
	    "cannot compute the occupancy of the kernel"));
}
