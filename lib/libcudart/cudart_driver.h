/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The driver seam of the native CUDA runtime.  The runtime reaches the
 * driver through one table, cudart_driver_api, that cudart_driver_seam.c
 * fills with dlopen and dlsym on first use.  Every driver call of the
 * runtime is written as the driver function it is (cuMemAlloc, ...); the
 * macros below turn the call into one through the table, so no object of
 * the runtime imports a driver symbol and the static archive needs no
 * -lcuda on the link line of its user.
 */
#ifndef CUDART_DRIVER_H_
#define CUDART_DRIVER_H_

#include <stddef.h>

#include <cuda.h>

/* The driver functions the runtime calls, once each. */
#define CUDART_DRIVER_FUNCTIONS(X)	\
	X(cuInit)			\
	X(cuDriverGetVersion)		\
	X(cuDeviceGetCount)		\
	X(cuDeviceGetName)		\
	X(cuDeviceTotalMem)		\
	X(cuDeviceGetAttribute)		\
	X(cuDevicePrimaryCtxRetain)	\
	X(cuDevicePrimaryCtxRelease)	\
	X(cuCtxSetCurrent)		\
	X(cuMemAlloc)			\
	X(cuMemFree)			\
	X(cuMemHostAlloc)		\
	X(cuMemFreeHost)		\
	X(cuMemcpyHtoD)			\
	X(cuMemcpyDtoH)			\
	X(cuMemcpyDtoD)			\
	X(cuMemsetD8)			\
	X(cuModuleLoadData)		\
	X(cuModuleGetFunction)		\
	X(cuModuleUnload)		\
	X(cuLaunchKernel)		\
	X(cuCtxSynchronize)		\
	X(cuMemGetInfo)			\
	X(cuStreamCreateWithPriority)	\
	X(cuStreamDestroy)		\
	X(cuStreamSynchronize)		\
	X(cuStreamQuery)		\
	X(cuStreamWaitEvent)		\
	X(cuCtxGetStreamPriorityRange)	\
	X(cuEventCreate)		\
	X(cuEventDestroy)		\
	X(cuEventRecord)		\
	X(cuEventSynchronize)		\
	X(cuEventQuery)			\
	X(cuEventElapsedTime)		\
	X(cuFuncGetAttribute)		\
	X(cuFuncSetAttribute)		\
	X(cuLaunchKernelEx)		\
	X(cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags)	\
	X(cuOccupancyMaxPotentialBlockSize)	\
	X(cuPointerGetAttributes)	\
	X(cuMemHostRegister)		\
	X(cuMemHostUnregister)

/* Optional entry points are absent in some supported Driver versions. */
#define CUDART_DRIVER_OPTIONAL_FUNCTIONS(X)	\
	X(cudaNativeFailureReason)	\
	X(cudaNativeProviderInUse)	\
	X(cudaNativeProviderHint)	\
	X(cuDeviceGetByPCIBusId)		\
	X(cuDeviceGetPCIBusId)		\
	X(cuMemHostGetDevicePointer)	\
	X(cuMemHostGetFlags)		\
	X(cuMemcpy3DAsync)		\
	X(cuModuleGetGlobal)		\
	X(cuGetProcAddress_v2)		\
	X(cuOccupancyMaxPotentialBlockSizeWithFlags) \
	X(cudaNativeDriverOccupancyVariableSMem)

struct cudart_driver_table {
#define CUDART_DRIVER_SLOT(name) __typeof__(name) *name;
	CUDART_DRIVER_FUNCTIONS(CUDART_DRIVER_SLOT)
	CUDART_DRIVER_OPTIONAL_FUNCTIONS(CUDART_DRIVER_SLOT)
#undef CUDART_DRIVER_SLOT
};

/* The table.  A slot is empty until cudart_driver_load succeeds. */
extern struct cudart_driver_table cudart_driver_api;

/* Load the driver library and fill the table.  Returns 0, or -1 with the
 * reason in reason (the name of the library, why it is missing, what to
 * do). */
int cudart_driver_load(char *reason, size_t size);

/* A call through the table.  An empty slot (the driver was never loaded)
 * answers CUDA_ERROR_NOT_INITIALIZED. */
#define CUDART_DRIVER_CALL(name, ...)					\
	(cudart_driver_api.name != NULL ?				\
	    cudart_driver_api.name(__VA_ARGS__) : CUDA_ERROR_NOT_INITIALIZED)

#define cuInit(...)			CUDART_DRIVER_CALL(cuInit, __VA_ARGS__)
#define cuDriverGetVersion(...)		CUDART_DRIVER_CALL(cuDriverGetVersion, __VA_ARGS__)
#define cuDeviceGetCount(...)		CUDART_DRIVER_CALL(cuDeviceGetCount, __VA_ARGS__)
#define cuDeviceGetName(...)		CUDART_DRIVER_CALL(cuDeviceGetName, __VA_ARGS__)
#define cuDeviceTotalMem(...)		CUDART_DRIVER_CALL(cuDeviceTotalMem, __VA_ARGS__)
#define cuDeviceGetAttribute(...)	CUDART_DRIVER_CALL(cuDeviceGetAttribute, __VA_ARGS__)
#define cuDeviceGetByPCIBusId(...)	CUDART_DRIVER_CALL(cuDeviceGetByPCIBusId, __VA_ARGS__)
#define cuDeviceGetPCIBusId(...)	CUDART_DRIVER_CALL(cuDeviceGetPCIBusId, __VA_ARGS__)
#define cuModuleGetGlobal(...)		CUDART_DRIVER_CALL(cuModuleGetGlobal, __VA_ARGS__)
#define cuDevicePrimaryCtxRetain(...)	CUDART_DRIVER_CALL(cuDevicePrimaryCtxRetain, __VA_ARGS__)
#define cuDevicePrimaryCtxRelease(...)	CUDART_DRIVER_CALL(cuDevicePrimaryCtxRelease, __VA_ARGS__)
#define cuCtxSetCurrent(...)		CUDART_DRIVER_CALL(cuCtxSetCurrent, __VA_ARGS__)
#define cuMemAlloc(...)			CUDART_DRIVER_CALL(cuMemAlloc, __VA_ARGS__)
#define cuMemFree(...)			CUDART_DRIVER_CALL(cuMemFree, __VA_ARGS__)
#define cuMemHostAlloc(...)		CUDART_DRIVER_CALL(cuMemHostAlloc, __VA_ARGS__)
#define cuMemFreeHost(...)		CUDART_DRIVER_CALL(cuMemFreeHost, __VA_ARGS__)
#define cuMemcpyHtoD(...)		CUDART_DRIVER_CALL(cuMemcpyHtoD, __VA_ARGS__)
#define cuMemcpyDtoH(...)		CUDART_DRIVER_CALL(cuMemcpyDtoH, __VA_ARGS__)
#define cuMemcpyDtoD(...)		CUDART_DRIVER_CALL(cuMemcpyDtoD, __VA_ARGS__)
#define cuMemsetD8(...)			CUDART_DRIVER_CALL(cuMemsetD8, __VA_ARGS__)
#define cuModuleLoadData(...)		CUDART_DRIVER_CALL(cuModuleLoadData, __VA_ARGS__)
#define cuModuleGetFunction(...)	CUDART_DRIVER_CALL(cuModuleGetFunction, __VA_ARGS__)
#define cuModuleUnload(...)		CUDART_DRIVER_CALL(cuModuleUnload, __VA_ARGS__)
#define cuLaunchKernel(...)		CUDART_DRIVER_CALL(cuLaunchKernel, __VA_ARGS__)
#define cuCtxSynchronize(...)		CUDART_DRIVER_CALL(cuCtxSynchronize, __VA_ARGS__)
#define cuMemGetInfo(...)		CUDART_DRIVER_CALL(cuMemGetInfo, __VA_ARGS__)
#define cuStreamCreateWithPriority(...)	CUDART_DRIVER_CALL(cuStreamCreateWithPriority, __VA_ARGS__)
#define cuStreamDestroy(...)		CUDART_DRIVER_CALL(cuStreamDestroy, __VA_ARGS__)
#define cuStreamSynchronize(...)	CUDART_DRIVER_CALL(cuStreamSynchronize, __VA_ARGS__)
#define cuStreamQuery(...)		CUDART_DRIVER_CALL(cuStreamQuery, __VA_ARGS__)
#define cuStreamWaitEvent(...)		CUDART_DRIVER_CALL(cuStreamWaitEvent, __VA_ARGS__)
#define cuCtxGetStreamPriorityRange(...)	CUDART_DRIVER_CALL(cuCtxGetStreamPriorityRange, __VA_ARGS__)
#define cuEventCreate(...)		CUDART_DRIVER_CALL(cuEventCreate, __VA_ARGS__)
#define cuEventDestroy(...)		CUDART_DRIVER_CALL(cuEventDestroy, __VA_ARGS__)
#define cuEventRecord(...)		CUDART_DRIVER_CALL(cuEventRecord, __VA_ARGS__)
#define cuEventSynchronize(...)		CUDART_DRIVER_CALL(cuEventSynchronize, __VA_ARGS__)
#define cuEventQuery(...)		CUDART_DRIVER_CALL(cuEventQuery, __VA_ARGS__)
#define cuEventElapsedTime(...)		CUDART_DRIVER_CALL(cuEventElapsedTime, __VA_ARGS__)
#define cuFuncGetAttribute(...)		CUDART_DRIVER_CALL(cuFuncGetAttribute, __VA_ARGS__)
#define cuFuncSetAttribute(...)		CUDART_DRIVER_CALL(cuFuncSetAttribute, __VA_ARGS__)
#define cuLaunchKernelEx(...)		CUDART_DRIVER_CALL(cuLaunchKernelEx, __VA_ARGS__)
#define cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(...)	CUDART_DRIVER_CALL(cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags, __VA_ARGS__)
#define cuOccupancyMaxPotentialBlockSize(...)	CUDART_DRIVER_CALL(cuOccupancyMaxPotentialBlockSize, __VA_ARGS__)
#define cuPointerGetAttributes(...)	CUDART_DRIVER_CALL(cuPointerGetAttributes, __VA_ARGS__)
#define cuMemHostRegister(...)		CUDART_DRIVER_CALL(cuMemHostRegister, __VA_ARGS__)
#define cuMemHostUnregister(...)	CUDART_DRIVER_CALL(cuMemHostUnregister, __VA_ARGS__)

/* The queries, with the answer of a driver that has none. */
const char *cudart_driver_failure_reason(void);
const char *cudart_driver_provider_in_use(void);
int cudart_driver_provider_hint(const char *name, char *buffer, size_t size);

#endif
