/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_runtime_api.h> - cuda-native SDK.  Runtime API
 * declarations for the native runtime in lib/libcudart.
 * These are the entry points a CUDA program calls; the runtime answers
 * each one from the Driver API of libcuda.  A call the driver cannot
 * make yet fails with cudaErrorNotSupported and names the reason; it
 * never reports a success it did not achieve.
 */
#ifndef CUDA_NATIVE_CUDA_RUNTIME_API_H_
#define CUDA_NATIVE_CUDA_RUNTIME_API_H_

/* FreeBSD uses the default C calling convention. */
#define CUDART_CB

#include <stddef.h>
#include <stdint.h>

#include "host_defines.h"
#include "driver_types.h"
#include "vector_types.h"

/*
 * The Runtime API level these headers implement: CUDA 13.0, the same level
 * as CUDA_VERSION in cuda.h.  Consumers guard modern paths on it.
 */
#define CUDART_VERSION 13000

#if defined(__cplusplus)
extern "C" {
#endif

/*
 * The declarations carry no execution-space attribute: a function declared
 * without one is a host function, which is what every entry point here
 * is.  The runtime that implements them is plain C, and clang ignores the
 * host attribute outside its CUDA mode with a warning.
 */

/*
 * Launch func on a grid of gridDim blocks of blockDim threads, with args
 * the array of pointers to its parameters, sharedMem bytes of dynamic
 * shared memory, on stream (0: the default stream).  clang's host-side
 * stub for a <<<...>>> launch calls this.
 */
extern cudaError_t cudaLaunchKernel(const void *func, dim3 gridDim,
    dim3 blockDim, void **args, size_t sharedMem, cudaStream_t stream);

/*
 * The shape and the attributes of a launch (cudaLaunchKernelExC).  The
 * attributes are the ones of cuLaunchKernelEx, and libcudart(3) says which
 * are taken and which are refused.
 */
typedef struct cudaLaunchConfig_st {
	dim3 gridDim;
	dim3 blockDim;
	size_t dynamicSmemBytes;
	cudaStream_t stream;
	cudaLaunchAttribute *attrs;
	unsigned int numAttrs;
} cudaLaunchConfig_t;
extern cudaError_t cudaLaunchKernelExC(const cudaLaunchConfig_t *config,
    const void *func, void **args);

/* ---- devices ---- */

/* The number of devices the driver exposes to this process. */
extern cudaError_t cudaGetDeviceCount(int *count);
/* The device the calling thread works on. */
extern cudaError_t cudaGetDevice(int *device);
/* Make device the calling thread's device; its primary context is
 * retained and made current. */
extern cudaError_t cudaSetDevice(int device);
extern cudaError_t cudaSetValidDevices(int *device_arr, int len);
/* The properties of a device, as the driver reports them. */
extern cudaError_t cudaGetDeviceProperties(struct cudaDeviceProp *prop,
    int device);
extern cudaError_t cudaChooseDevice(int *device, const struct cudaDeviceProp *prop);
/* Release the primary context the runtime retained for the calling
 * thread's device. */
extern cudaError_t cudaDeviceReset(void);
/* Wait for every work of the calling thread's device. */
extern cudaError_t cudaDeviceSynchronize(void);
/* One attribute of a device; the attribute is a cudaDeviceAttr. */
extern cudaError_t cudaDeviceGetAttribute(int *value,
    enum cudaDeviceAttr attr, int device);
extern cudaError_t cudaDeviceGetByPCIBusId(int *device, const char *pciBusId);
extern cudaError_t cudaDeviceGetPCIBusId(char *pciBusId, int len, int device);
/* How the calling thread's device is waited for; the flags are
 * cudaDeviceFlags, and the schedule is the library's own, so the call
 * records the flags and changes nothing else. */
extern cudaError_t cudaSetDeviceFlags(unsigned int flags);
extern cudaError_t cudaGetDeviceFlags(unsigned int *flags);
/* The least and the greatest priority of a stream. */
extern cudaError_t cudaDeviceGetStreamPriorityRange(int *leastPriority,
    int *greatestPriority);
/* Whether device can address the memory of peer, and the access of the two
 * to each other's memory. */
extern cudaError_t cudaDeviceCanAccessPeer(int *canAccessPeer, int device,
    int peerDevice);
extern cudaError_t cudaDeviceEnablePeerAccess(int peerDevice,
    unsigned int flags);
extern cudaError_t cudaDeviceDisablePeerAccess(int peerDevice);

/* ---- memory ---- */

extern struct cudaChannelFormatDesc cudaCreateChannelDesc(int x, int y,
    int z, int w, enum cudaChannelFormatKind f);

static __inline__ struct cudaExtent
make_cudaExtent(size_t width, size_t height, size_t depth)
{
	struct cudaExtent extent;

	extent.width = width;
	extent.height = height;
	extent.depth = depth;
	return (extent);
}

static __inline__ struct cudaPitchedPtr
make_cudaPitchedPtr(void *ptr, size_t pitch, size_t xsize, size_t ysize)
{
	struct cudaPitchedPtr pitched;

	pitched.ptr = ptr;
	pitched.pitch = pitch;
	pitched.xsize = xsize;
	pitched.ysize = ysize;
	return (pitched);
}

extern cudaError_t cudaMalloc(void **ptr, size_t size);
extern cudaError_t cudaMallocPitch(void **devPtr, size_t *pitch, size_t width,
    size_t height);
extern cudaError_t cudaMalloc3D(struct cudaPitchedPtr *pitchedDevPtr,
    struct cudaExtent extent);
extern cudaError_t cudaFree(void *ptr);
/* Copy to and from a __device__ or __constant__ variable by its host shadow,
 * and query its device address or size. */
extern cudaError_t cudaMemcpyToSymbol(const void *symbol, const void *src,
    size_t count, size_t offset, cudaMemcpyKind kind);
extern cudaError_t cudaMemcpyFromSymbol(void *dst, const void *symbol,
    size_t count, size_t offset, cudaMemcpyKind kind);
extern cudaError_t cudaGetSymbolAddress(void **devPtr, const void *symbol);
extern cudaError_t cudaGetSymbolSize(size_t *size, const void *symbol);
extern cudaError_t cudaMallocHost(void **ptr, size_t size);
extern cudaError_t cudaHostAlloc(void **ptr, size_t size, unsigned int flags);
extern cudaError_t cudaFreeHost(void *ptr);
/* Memory the host and the device both address.  Declared only: libcudart
 * does not define it, so a call is a link error that names the function. */
extern cudaError_t cudaMallocManaged(void **devPtr, size_t size,
    unsigned int flags __dv(cudaMemAttachGlobal));
extern cudaError_t cudaMemcpy(void *dst, const void *src,
    size_t count, cudaMemcpyKind kind);
extern cudaError_t cudaMemcpyAsync(void *dst, const void *src,
    size_t count, cudaMemcpyKind kind, cudaStream_t stream);
extern cudaError_t cudaMemGetInfo(size_t *free, size_t *total);
extern cudaError_t cudaMemcpy2D(void *dst, size_t dpitch, const void *src,
    size_t spitch, size_t width, size_t height, cudaMemcpyKind kind);
extern cudaError_t cudaMemcpy2DAsync(void *dst, size_t dpitch,
    const void *src, size_t spitch, size_t width, size_t height,
    cudaMemcpyKind kind, cudaStream_t stream);
extern cudaError_t cudaMemcpy3D(const struct cudaMemcpy3DParms *params);
extern cudaError_t cudaMemcpyPeer(void *dst, int dstDevice, const void *src,
    int srcDevice, size_t count);
extern cudaError_t cudaMemcpyPeerAsync(void *dst, int dstDevice,
    const void *src, int srcDevice, size_t count, cudaStream_t stream);
/* What the library knows of a pointer: the kind of memory, the device it
 * belongs to and the two addresses it has.  A pointer that is not the
 * library's is cudaMemoryTypeUnregistered, with no device. */
extern cudaError_t cudaPointerGetAttributes(
    struct cudaPointerAttributes *attributes, const void *ptr);
extern cudaError_t cudaHostRegister(void *ptr, size_t size,
    unsigned int flags);
extern cudaError_t cudaHostUnregister(void *ptr);
/* The device pointer of host memory that was mapped into the device (made
 * with cudaHostAllocMapped). */
extern cudaError_t cudaHostGetDevicePointer(void **pDevice, void *pHost,
    unsigned int flags);
/* The flags cudaHostAlloc was given (cudaHostAllocPortable, _Mapped and
 * _WriteCombined). */
extern cudaError_t cudaHostGetFlags(unsigned int *pFlags, void *pHost);
extern cudaError_t cudaMemset(void *dst, int value, size_t count);
extern cudaError_t cudaMemsetAsync(void *dst, int value,
    size_t count, cudaStream_t stream);

/* ---- streams and events ---- */

extern cudaError_t cudaStreamCreate(cudaStream_t *stream);
extern cudaError_t cudaStreamCreateWithFlags(cudaStream_t *stream,
    unsigned int flags);
extern cudaError_t cudaStreamCreateWithPriority(cudaStream_t *stream,
    unsigned int flags, int priority);
extern cudaError_t cudaStreamWaitEvent(cudaStream_t stream,
    cudaEvent_t event, unsigned int flags
#ifdef __cplusplus
    = cudaEventWaitDefault
#endif
    );
extern cudaError_t cudaStreamDestroy(cudaStream_t stream);
extern cudaError_t cudaStreamSynchronize(cudaStream_t stream);
extern cudaError_t cudaStreamQuery(cudaStream_t stream);
extern cudaError_t cudaEventCreate(cudaEvent_t *event);
extern cudaError_t cudaEventCreateWithFlags(cudaEvent_t *event,
    unsigned int flags);
extern cudaError_t cudaEventDestroy(cudaEvent_t event);
extern cudaError_t cudaEventRecord(cudaEvent_t event,
    cudaStream_t stream);
extern cudaError_t cudaEventSynchronize(cudaEvent_t event);
extern cudaError_t cudaEventQuery(cudaEvent_t event);
extern cudaError_t cudaEventElapsedTime(float *ms, cudaEvent_t start,
    cudaEvent_t end);
extern cudaError_t cudaThreadExchangeStreamCaptureMode(
    enum cudaStreamCaptureMode *mode);

/*
 * ---- stream capture and graphs ----
 * Declared so that programs compile; libcudart defines none of them yet, so
 * a call is a link error that names the function.
 */

extern cudaError_t cudaStreamIsCapturing(cudaStream_t stream,
    enum cudaStreamCaptureStatus *pCaptureStatus);
extern cudaError_t cudaStreamBeginCapture(cudaStream_t stream,
    enum cudaStreamCaptureMode mode);
extern cudaError_t cudaStreamEndCapture(cudaStream_t stream,
    cudaGraph_t *pGraph);
/* The CUDA 12 form: the flags default to 0.  <cuda_runtime.h> adds the form
 * with an error node and a log buffer that ggml-cuda calls. */
extern cudaError_t cudaGraphInstantiate(cudaGraphExec_t *pGraphExec,
    cudaGraph_t graph, unsigned long long flags __dv(0));
extern cudaError_t cudaGraphLaunch(cudaGraphExec_t graphExec,
    cudaStream_t stream);
extern cudaError_t cudaGraphDestroy(cudaGraph_t graph);
extern cudaError_t cudaGraphExecDestroy(cudaGraphExec_t graphExec);

/* The parameters of a kernel node. */
struct cudaKernelNodeParams {
	void *func;
	dim3 gridDim;
	dim3 blockDim;
	unsigned int sharedMemBytes;
	void **kernelParams;
	void **extra;
};
typedef struct cudaKernelNodeParams cudaKernelNodeParams;

/* The nodes of a graph: with nodes null, numNodes is set to their number;
 * otherwise up to *numNodes are written and *numNodes is set to the number
 * written. */
extern cudaError_t cudaGraphGetNodes(cudaGraph_t graph,
    cudaGraphNode_t *nodes, size_t *numNodes);
extern cudaError_t cudaGraphNodeGetType(cudaGraphNode_t node,
    enum cudaGraphNodeType *pType);
extern cudaError_t cudaGraphKernelNodeGetParams(cudaGraphNode_t node,
    struct cudaKernelNodeParams *pNodeParams);
extern cudaError_t cudaGraphKernelNodeSetParams(cudaGraphNode_t node,
    const struct cudaKernelNodeParams *pNodeParams);
extern cudaError_t cudaGraphKernelNodeGetAttribute(cudaGraphNode_t hNode,
    cudaLaunchAttributeID attr, cudaLaunchAttributeValue *value_out);
/* Update an executable graph from a graph of the same shape; a graph that
 * cannot be updated is cudaErrorGraphExecUpdateFailure, with the reason in
 * resultInfo. */
extern cudaError_t cudaGraphExecUpdate(cudaGraphExec_t hGraphExec,
    cudaGraph_t hGraph, cudaGraphExecUpdateResultInfo *resultInfo);

/* ---- kernels ---- */

extern cudaError_t cudaFuncGetAttributes(
    struct cudaFuncAttributes *attr, const void *func);
extern cudaError_t cudaFuncSetAttribute(const void *func,
    enum cudaFuncAttribute attr, int value);
extern cudaError_t cudaOccupancyMaxActiveBlocksPerMultiprocessor(
    int *numBlocks, const void *func, int blockSize, size_t dynamicSMemSize);
extern cudaError_t cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(
    int *numBlocks, const void *func, int blockSize, size_t dynamicSMemSize,
    unsigned int flags);
extern cudaError_t cudaOccupancyMaxPotentialBlockSize(int *minGridSize,
    int *blockSize, const void *func, size_t dynamicSMemSize);
extern cudaError_t cudaOccupancyMaxPotentialBlockSizeWithFlags(
    int *minGridSize, int *blockSize, const void *func, size_t dynamicSMemSize,
    int blockSizeLimit, unsigned int flags);
/* Synchronous callback bridge for the typed variable shared memory API. */
extern cudaError_t cudaNativeRuntimeOccupancyVariableSMem(int *minGridSize,
    int *blockSize, const void *func, size_t (*sizeForBlock)(int, void *),
    void *user, int blockSizeLimit);

/* ---- errors and versions ---- */

extern cudaError_t cudaGetLastError(void);
extern cudaError_t cudaPeekAtLastError(void);
/*
 * The name and the text of an error code, as the Runtime API reference
 * documents them: the string is the answer.  A code the runtime does not
 * know is answered with "unrecognized error code", never a null pointer.
 */
extern const char *cudaGetErrorName(cudaError_t error);
extern const char *cudaGetErrorString(cudaError_t error);
extern cudaError_t cudaRuntimeGetVersion(int *version);
extern cudaError_t cudaDriverGetVersion(int *version);
extern cudaError_t cudaGetDriverEntryPoint(const char *symbol, void **funcPtr,
    unsigned long long flags, cudaDriverEntryPointQueryResult *driverStatus
#ifdef __cplusplus
    = NULL
#endif
    );

extern cudaError_t cudaGetDriverEntryPointByVersion(const char *symbol,
    void **funcPtr, unsigned int cudaVersion, unsigned long long flags,
    cudaDriverEntryPointQueryResult *driverStatus
#ifdef __cplusplus
    = NULL
#endif
    );


/* ---- the registration contract of clang's CUDA mode ---- */

/*
 * A fat binary is registered before any of its kernels is launched.  The
 * wrapper is the one clang's generated code passes; the handle is the
 * registration this runtime keeps.
 */
extern void **__cudaRegisterFatBinary(void *wrapper);
extern void __cudaRegisterFatBinaryEnd(void **handle);
extern void __cudaUnregisterFatBinary(void **handle);
/*
 * One kernel of a fat binary.  The host stub is the pointer a launch
 * names; the device name is the name the fat binary gives the kernel.
 * The runtime looks a launch up by the host stub.
 */
extern int __cudaRegisterFunction(void **handle, const void *hostFunc,
    const char *deviceFunc, const char *deviceName, int threadLimit,
    void *tid, void *bid, void *blockDim, void *gridDim, void *wordSize);
extern void __cudaRegisterVar(void **handle, void *hostVar,
    const char *deviceAddress, const char *deviceName, int external,
    size_t size, int constant, int global);
extern void __cudaRegisterManagedVar(void **handle, void *hostVar,
    const char *deviceAddress, const char *deviceName, size_t size,
    int flags);
extern void __cudaRegisterSurface(void **handle, void *hostVar,
    const char *deviceAddress, const char *deviceName, int external,
    int dim);
extern void __cudaRegisterTexture(void **handle, void *hostVar,
    const char *deviceAddress, const char *deviceName, int normalized,
    int external, int dim);

/* The configuration of the launch that follows, per thread. */
extern unsigned int __cudaPushCallConfiguration(dim3 gridDim, dim3 blockDim,
    size_t sharedMem, void *stream);
extern int __cudaPopCallConfiguration(dim3 *gridDim, dim3 *blockDim,
    size_t *sharedMem, void **stream);

/* ---- the cuda-native extensions of the runtime ---- */

/* The reason of the last failure of the calling thread, or null when the
 * thread has no failure to report.  The reason names what the runtime
 * could not do. */
extern const char *cudaNativeLastFailureReason(void);
/* The number of kernels the registration contract registered. */
extern unsigned cudaNativeKernelCount(void);
/* The device name of the registered kernel at the given index, written
 * whole or not at all. */
extern int cudaNativeKernelName(unsigned index, char *buffer, size_t size);
/* The device name of the kernel the given host stub belongs to, written
 * whole or not at all. */
extern int cudaNativeKernelHostStub(const void *hostStub, char *buffer,
    size_t size);
/* The number of fat binaries the registration contract registered. */
extern unsigned cudaNativeFatBinaryCount(void);
/* The number of members of the fat binary at the given index. */
extern int cudaNativeFatBinaryMembers(unsigned index, unsigned *members);
/* The release of the runtime: major * 10000 + minor * 100 + patch. */
extern int cudaNativeRuntimeVersion(void);
/* The same release as text. */
extern const char *cudaNativeRuntimeVersionString(void);

#if defined(__cplusplus)
}
#endif

#endif /* CUDA_NATIVE_CUDA_RUNTIME_API_H_ */
