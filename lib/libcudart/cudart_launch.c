/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The launches and the kernels of the runtime.  A launch is answered from
 * the registration contract: the host stub a launch names is looked up in
 * the table the registration filled, the module of its fat binary is loaded
 * by the driver on the first launch, and the kernel runs through
 * cuLaunchKernel.  The driver runs a launch to its end before it returns.
 * The queries about a kernel (attributes, occupancy) are the driver calls of
 * the same meaning on the function the registration resolved, and so is the
 * launch with attributes.
 */
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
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
	    blockDim.x, blockDim.y, blockDim.z, (unsigned int)sharedMem, stream,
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

/* The driver function of a kernel a call names, with the context of the
 * calling thread's device current. */
static cudaError_t
function_enter(const void *func, CUfunction *function, const char **name,
    int *device)
{
	cudaError_t status;

	if (func == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the kernel pointer is null"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = kernel_lookup(func, name);
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(device);
	if (status != cudaSuccess)
		return (status);
	return (cudart_kernel_function(func, *device, function));
}

/* One attribute of a kernel, asked of the driver. */
static cudaError_t
function_value(CUfunction function, CUfunction_attribute attribute, int *value)
{
	CUresult result = cuFuncGetAttribute(value, attribute, function);

	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "report an attribute of the kernel"));
	return (cudaSuccess);
}

cudaError_t
cudaFuncGetAttributes(struct cudaFuncAttributes *attr, const void *func)
{
	static const struct {
		CUfunction_attribute attribute;
		size_t offset;
	} ints[] = {
		{ CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES,
		    offsetof(struct cudaFuncAttributes, localSizeBytes) },
		{ CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK,
		    offsetof(struct cudaFuncAttributes, maxThreadsPerBlock) },
		{ CU_FUNC_ATTRIBUTE_NUM_REGS,
		    offsetof(struct cudaFuncAttributes, numRegs) },
		{ CU_FUNC_ATTRIBUTE_CACHE_MODE_CA,
		    offsetof(struct cudaFuncAttributes, cacheModeCausal) },
		{ CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES,
		    offsetof(struct cudaFuncAttributes, maxDynamicSharedSizeBytes) },
		{ CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT,
		    offsetof(struct cudaFuncAttributes,
		    preferredSharedMemoryCarveout) }
	};
	struct cudaFuncAttributes found;
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	int value = 0, device = 0;
	size_t i;

	if (attr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the attributes output pointer is null"));
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	memset(&found, 0, sizeof(found));
	for (i = 0; i < sizeof(ints) / sizeof(ints[0]) && status == cudaSuccess;
	    i++) {
		status = function_value(function, ints[i].attribute, &value);
		memcpy((char *)&found + ints[i].offset, &value, sizeof(value));
	}
	if (status == cudaSuccess)
		status = function_value(function,
		    CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES, &value);
	found.sharedSizeBytes = (size_t)value;
	if (status == cudaSuccess)
		status = function_value(function,
		    CU_FUNC_ATTRIBUTE_CONST_SIZE_BYTES, &value);
	found.constSizeBytes = (size_t)value;
	if (status == cudaSuccess)
		status = function_value(function, CU_FUNC_ATTRIBUTE_PTX_VERSION,
		    &value);
	found.ptxVersion = (size_t)value;
	if (status == cudaSuccess)
		status = function_value(function,
		    CU_FUNC_ATTRIBUTE_BINARY_VERSION, &value);
	found.binaryVersion = value;
	if (status != cudaSuccess)
		return (status);
	(void)snprintf(found.name, sizeof(found.name), "%s", name);
	*attr = found;
	return (cudaSuccess);
}

cudaError_t
cudaFuncSetAttribute(const void *func, enum cudaFuncAttribute attr,
    int value)
{
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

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
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	result = cuFuncSetAttribute(function, (CUfunction_attribute)attr, value);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not set "
		    "the attribute of the kernel"));
	return (cudaSuccess);
}

cudaError_t
cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(int *numBlocks,
    const void *func, int blockSize, size_t dynamicSMemSize,
    unsigned int flags)
{
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (numBlocks == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the block count output pointer is null"));
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	result = cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(numBlocks,
	    function, blockSize, dynamicSMemSize, flags);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "compute the occupancy of the kernel"));
	return (cudaSuccess);
}

cudaError_t
cudaOccupancyMaxActiveBlocksPerMultiprocessor(int *numBlocks,
    const void *func, int blockSize, size_t dynamicSMemSize)
{
	return (cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(numBlocks,
	    func, blockSize, dynamicSMemSize, cudaOccupancyDefault));
}

cudaError_t
cudaOccupancyMaxPotentialBlockSizeWithFlags(int *minGridSize, int *blockSize,
    const void *func, size_t dynamicSMemSize, int blockSizeLimit,
    unsigned int flags)
{
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (minGridSize == NULL || blockSize == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the output pointer of the block size is null"));
	if (blockSizeLimit < 0 ||
	    (flags & ~(unsigned int)cudaOccupancyDisableCachingOverride) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the occupancy limit or flags are invalid"));
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	if (flags == cudaOccupancyDefault)
		result = cuOccupancyMaxPotentialBlockSize(minGridSize, blockSize,
		    function, NULL, dynamicSMemSize, blockSizeLimit);
	else if (cudart_driver_api.cuOccupancyMaxPotentialBlockSizeWithFlags == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver cannot honor occupancy flags"));
	else
		result = cudart_driver_api.cuOccupancyMaxPotentialBlockSizeWithFlags(
		    minGridSize, blockSize, function, NULL, dynamicSMemSize,
		    blockSizeLimit, flags);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "compute the occupancy of the kernel"));
	return (cudaSuccess);
}

cudaError_t
cudaOccupancyMaxPotentialBlockSize(int *minGridSize, int *blockSize,
    const void *func, size_t dynamicSMemSize)
{
	return (cudaOccupancyMaxPotentialBlockSizeWithFlags(minGridSize,
	    blockSize, func, dynamicSMemSize, 0, cudaOccupancyDefault));
}

cudaError_t
cudaNativeRuntimeOccupancyVariableSMem(int *minGridSize, int *blockSize,
    const void *func, size_t (*sizeForBlock)(int, void *), void *user,
    int blockSizeLimit)
{
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (minGridSize == NULL || blockSize == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the output pointer of the block size is null"));
	if (sizeForBlock == NULL || blockSizeLimit < 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the shared-memory callback is null or the block size "
		    "limit is negative"));
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cudaNativeDriverOccupancyVariableSMem == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver has no variable shared-memory occupancy query"));
	result = cudart_driver_api.cudaNativeDriverOccupancyVariableSMem(
	    minGridSize, blockSize, function, sizeForBlock, user, blockSizeLimit);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "compute the occupancy of the kernel"));
	return (cudaSuccess);
}

/* The launch of cudaLaunchKernelExC as the driver asks for it: the attributes
 * of the runtime are the attributes of the driver, byte for byte. */
cudaError_t
cudaLaunchKernelExC(const cudaLaunchConfig_t *config, const void *func,
    void **args)
{
	CUlaunchConfig driver;
	CUfunction function = NULL;
	const char *name = NULL;
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (config == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the launch configuration is null"));
	status = function_enter(func, &function, &name, &device);
	if (status != cudaSuccess)
		return (status);
	status = config_check(config->gridDim, config->blockDim,
	    config->dynamicSmemBytes, device);
	if (status != cudaSuccess)
		return (status);
	memset(&driver, 0, sizeof(driver));
	driver.gridDimX = config->gridDim.x;
	driver.gridDimY = config->gridDim.y;
	driver.gridDimZ = config->gridDim.z;
	driver.blockDimX = config->blockDim.x;
	driver.blockDimY = config->blockDim.y;
	driver.blockDimZ = config->blockDim.z;
	driver.sharedMemBytes = (unsigned int)config->dynamicSmemBytes;
	driver.hStream = config->stream;
	driver.attrs = (CUlaunchAttribute *)config->attrs;
	driver.numAttrs = config->numAttrs;
	result = cuLaunchKernelEx(&driver, function, args, NULL);
	if (result != CUDA_SUCCESS)
		status = cudart_driver_fail(result, "the driver refused or "
		    "failed the launch");
	cudart_trace_launch((int)status);
	return (status);
}
