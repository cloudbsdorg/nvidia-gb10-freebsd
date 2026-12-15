/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <driver_types.h> - cuda-native SDK.  Runtime API types:
 * the error codes and the opaque stream and event handles.  Error values
 * are the numbers the public CUDA Runtime API reference documents.  The
 * list is the set of codes the native runtime knows: it names every one
 * of them and it returns the ones its entry points can report.
 */
#ifndef CUDA_NATIVE_DRIVER_TYPES_H_
#define CUDA_NATIVE_DRIVER_TYPES_H_

#include <stddef.h>
#include <stdint.h>

#include "host_defines.h"

enum cudaError {
	cudaSuccess = 0,
	cudaErrorInvalidValue = 1,
	cudaErrorMemoryAllocation = 2,
	cudaErrorInitializationError = 3,
	cudaErrorInvalidConfiguration = 9,
	cudaErrorInvalidPitchValue = 12,
	cudaErrorInvalidMemcpyDirection = 21,
	cudaErrorInvalidDeviceFunction = 98,
	cudaErrorNoDevice = 100,
	cudaErrorInvalidDevice = 101,
	cudaErrorInvalidKernelImage = 200,
	cudaErrorNoKernelImageForDevice = 209,
	cudaErrorInvalidPtx = 218,
	cudaErrorJitCompilerNotFound = 221,
	cudaErrorSymbolNotFound = 500,
	cudaErrorInvalidResourceHandle = 400,
	cudaErrorNotReady = 600,
	cudaErrorIllegalAddress = 700,
	cudaErrorLaunchOutOfResources = 701,
	cudaErrorLaunchTimeout = 702,
	cudaErrorLaunchFailure = 719,
	cudaErrorNotSupported = 801,
	cudaErrorUnknown = 999
};
typedef enum cudaError cudaError_t;

/* The direction of a copy.  The values are the ones the public CUDA
 * Runtime API reference documents. */
enum cudaMemcpyKind {
	cudaMemcpyHostToHost = 0,
	cudaMemcpyHostToDevice = 1,
	cudaMemcpyDeviceToHost = 2,
	cudaMemcpyDeviceToDevice = 3,
	cudaMemcpyDefault = 4
};
typedef enum cudaMemcpyKind cudaMemcpyKind;

/* The rounding of a conversion, as the 4-bit conversion functions of the CUDA
 * Math API take it (the 8-bit ones take a saturation mode). */
enum cudaRoundMode {
	cudaRoundNearest = 0,
	cudaRoundZero = 1,
	cudaRoundPosInf = 2,
	cudaRoundMinInf = 3
};

/* The flags a stream or an event is created with. */
enum cudaStreamFlags {
	cudaStreamDefault = 0,
	cudaStreamNonBlocking = 1
};
typedef enum cudaStreamFlags cudaStreamFlags;

enum cudaEventFlags {
	cudaEventDefault = 0,
	cudaEventBlockingSync = 1,
	cudaEventDisableTiming = 2
};
typedef enum cudaEventFlags cudaEventFlags;

/* The attributes of a kernel the runtime reports. */
enum cudaFuncAttribute {
	cudaFuncAttributeMaxDynamicSharedMemorySize = 8,
	cudaFuncAttributePreferredSharedMemoryCarveout = 9
};
typedef enum cudaFuncAttribute cudaFuncAttribute;

/*
 * The properties of a device.  The fields are the ones the public CUDA
 * Runtime API reference lists, in its order, up to the PCI identity; the
 * runtime fills the fields it can read from the driver and leaves the
 * others at zero.  A program that exchanges this structure with a program
 * built against another SDK must not: the structure is this SDK's.
 */
struct cudaDeviceProp {
	char name[256];
	size_t totalGlobalMem;
	size_t sharedMemPerBlock;
	int regsPerBlock;
	int warpSize;
	int maxThreadsPerBlock;
	int maxThreadsDim[3];
	int maxGridSize[3];
	int clockRate;
	size_t totalConstMem;
	int major;
	int minor;
	size_t textureAlignment;
	int deviceOverlap;
	int multiProcessorCount;
	int kernelExecTimeoutEnabled;
	int integrated;
	int canMapHostMemory;
	int canUseMapHostMemory;
	int computeMode;
	int concurrentKernels;
	int ECCEnabled;
	int luid;
	int luidDeviceNodeMask;
	int luidSameDeviceGroup;
	int pciBusID;
	int pciDeviceID;
	int pciDomainID;
};

/* What the runtime knows about one kernel. */
struct cudaFuncAttributes {
	size_t sharedSizeBytes;
	size_t constSizeBytes;
	int localSizeBytes;
	int maxThreadsPerBlock;
	int numRegs;
	size_t ptxVersion;
	char name[256];
	int64_t binaryVersion;
	int cacheModeCausal;
	int maxDynamicSharedSizeBytes;
	int preferredSharedMemoryCarveout;
};

/* The attributes of a launch (cudaLaunchKernelExC): the numbers of the
 * ones of the Driver API, which the runtime passes on. */
enum cudaLaunchAttributeID {
	cudaLaunchAttributeIgnore = 0,
	cudaLaunchAttributeAccessPolicyWindow = 1,
	cudaLaunchAttributeCooperative = 2,
	cudaLaunchAttributeSynchronizationPolicy = 3,
	cudaLaunchAttributeClusterDimension = 4,
	cudaLaunchAttributeClusterSchedulingPolicyPreference = 5,
	cudaLaunchAttributeProgrammaticStreamSerialization = 6,
	cudaLaunchAttributeProgrammaticEvent = 7,
	cudaLaunchAttributePriority = 8,
	cudaLaunchAttributeMemSyncDomainMap = 9,
	cudaLaunchAttributeMemSyncDomain = 10,
	cudaLaunchAttributePreferredClusterDimension = 11,
	cudaLaunchAttributeLaunchCompletionEvent = 12,
	cudaLaunchAttributeDeviceUpdatableKernelNode = 13,
	cudaLaunchAttributePreferredSharedMemoryCarveout = 14
};
typedef enum cudaLaunchAttributeID cudaLaunchAttributeID;

/* The value of an attribute: the members this SDK names, in the 64 bytes
 * the reference gives the union. */
union cudaLaunchAttributeValue {
	char pad[64];
	struct {
		void *base_ptr;
		size_t num_bytes;
		float hitRatio;
		int hitProp;
		int missProp;
	} accessPolicyWindow;
	int cooperative;
	int priority;
	struct {
		unsigned int x;
		unsigned int y;
		unsigned int z;
	} clusterDim;
	int programmaticStreamSerializationAllowed;
};
typedef union cudaLaunchAttributeValue cudaLaunchAttributeValue;

struct cudaLaunchAttribute {
	cudaLaunchAttributeID id;
	char pad[8 - sizeof(cudaLaunchAttributeID)];
	cudaLaunchAttributeValue val;
};
typedef struct cudaLaunchAttribute cudaLaunchAttribute;

/* Opaque handles. */
typedef struct CUstream_st *cudaStream_t;
typedef struct CUevent_st *cudaEvent_t;
typedef struct CUgraph_st *cudaGraph_t;
typedef struct CUgraphExec_st *cudaGraphExec_t;
typedef struct CUgraphNode_st *cudaGraphNode_t;

/*
 * The two default streams that are handles and not null: the legacy default
 * stream (handle 1) and the default stream of the calling thread (handle 2).
 */
#define cudaStreamLegacy ((cudaStream_t)0x1)
#define cudaStreamPerThread ((cudaStream_t)0x2)

/* Whether a stream is being captured into a graph. */
enum cudaStreamCaptureStatus {
	cudaStreamCaptureStatusNone = 0,
	cudaStreamCaptureStatusActive = 1,
	cudaStreamCaptureStatusInvalidated = 2
};

/* What a capture does with the calls of other threads. */
enum cudaStreamCaptureMode {
	cudaStreamCaptureModeGlobal = 0,
	cudaStreamCaptureModeThreadLocal = 1,
	cudaStreamCaptureModeRelaxed = 2
};

/* Texture and surface objects are 64-bit handles. */
typedef unsigned long long cudaTextureObject_t;
typedef unsigned long long cudaSurfaceObject_t;

/* What a texture fetch returns, and what a surface access out of range does. */
enum cudaTextureReadMode {
	cudaReadModeElementType = 0,
	cudaReadModeNormalizedFloat = 1
};
enum cudaSurfaceBoundaryMode {
	cudaBoundaryModeZero = 0,
	cudaBoundaryModeClamp = 1,
	cudaBoundaryModeTrap = 2
};

#endif /* CUDA_NATIVE_DRIVER_TYPES_H_ */
