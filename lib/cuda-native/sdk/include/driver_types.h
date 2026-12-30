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
	/* The graph update failure is the one code of the 900s here. */
	cudaErrorGraphExecUpdateFailure = (910),
	cudaErrorInvalidPitchValue = 12,
	cudaErrorInvalidSymbol = 13,
	cudaErrorInvalidMemcpyDirection = 21,
	cudaErrorInvalidDeviceFunction = 98,
	cudaErrorNoDevice = 100,
	cudaErrorInvalidDevice = 101,
	cudaErrorInvalidKernelImage = 200,
	cudaErrorNoKernelImageForDevice = 209,
	cudaErrorPeerAccessUnsupported = 217,
	cudaErrorInvalidPtx = 218,
	cudaErrorJitCompilerNotFound = 221,
	cudaErrorSymbolNotFound = 500,
	cudaErrorInvalidResourceHandle = 400,
	cudaErrorNotReady = 600,
	cudaErrorIllegalAddress = 700,
	cudaErrorLaunchOutOfResources = 701,
	cudaErrorLaunchTimeout = 702,
	cudaErrorPeerAccessAlreadyEnabled = 704,
	cudaErrorPeerAccessNotEnabled = 705,
	cudaErrorHostMemoryAlreadyRegistered = 712,
	cudaErrorHostMemoryNotRegistered = 713,
	cudaErrorLaunchFailure = 719,
	cudaErrorNotSupported = 801,
	cudaErrorUnknown = 999
};
typedef enum cudaError cudaError_t;

/* Driver symbol search modes and outcomes from the Runtime API. */
enum cudaGetDriverEntryPointFlags {
	cudaEnableDefault = 0,
	cudaEnableLegacyStream = 1,
	cudaEnablePerThreadDefaultStream = 2
};

enum cudaDriverEntryPointQueryResult {
	cudaDriverEntryPointSuccess = 0,
	cudaDriverEntryPointSymbolNotFound = 1,
	cudaDriverEntryPointVersionNotSufficent = 2
};
typedef enum cudaDriverEntryPointQueryResult cudaDriverEntryPointQueryResult;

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

/* Descriptors shared with the public Runtime 3D copy ABI. */
typedef struct cudaArray *cudaArray_t;

/* Offsets in a pitched linear volume: bytes, rows and slices. */
typedef struct cudaPos {
	size_t x, y, z;
} cudaPos;

/* A pitched linear region's width in bytes, height in rows and depth in slices. */
typedef struct cudaExtent {
	size_t width, height, depth;
} cudaExtent;

typedef struct cudaPitchedPtr {
	void *ptr;
	size_t pitch;	/* Byte stride between rows. */
	size_t xsize;	/* Logical width of a row in bytes. */
	size_t ysize;	/* Number of rows per slice. */
} cudaPitchedPtr;

typedef struct cudaMemcpy3DParms {
	cudaArray_t srcArray;
	struct cudaPos srcPos;
	struct cudaPitchedPtr srcPtr;
	cudaArray_t dstArray;
	struct cudaPos dstPos;
	struct cudaPitchedPtr dstPtr;
	struct cudaExtent extent;
	enum cudaMemcpyKind kind;
} cudaMemcpy3DParms;

/* Storage encoding of the channels in a CUDA array element.
 * Each format family starts at its published ABI value. Keep the
 * documented order within each family. */
enum cudaChannelFormatKind {
	cudaChannelFormatKindSigned = 0,
	cudaChannelFormatKindUnsigned,
	cudaChannelFormatKindFloat,
	cudaChannelFormatKindNone,
	cudaChannelFormatKindNV12,

	cudaChannelFormatKindUnsignedNormalized8X1 = 5,
	cudaChannelFormatKindUnsignedNormalized8X2,
	cudaChannelFormatKindUnsignedNormalized8X4,
	cudaChannelFormatKindUnsignedNormalized16X1,
	cudaChannelFormatKindUnsignedNormalized16X2,
	cudaChannelFormatKindUnsignedNormalized16X4,

	cudaChannelFormatKindSignedNormalized8X1 = 11,
	cudaChannelFormatKindSignedNormalized8X2,
	cudaChannelFormatKindSignedNormalized8X4,
	cudaChannelFormatKindSignedNormalized16X1,
	cudaChannelFormatKindSignedNormalized16X2,
	cudaChannelFormatKindSignedNormalized16X4,

	cudaChannelFormatKindUnsignedBlockCompressed1 = 17,
	cudaChannelFormatKindUnsignedBlockCompressed1SRGB,
	cudaChannelFormatKindUnsignedBlockCompressed2,
	cudaChannelFormatKindUnsignedBlockCompressed2SRGB,
	cudaChannelFormatKindUnsignedBlockCompressed3,
	cudaChannelFormatKindUnsignedBlockCompressed3SRGB,
	cudaChannelFormatKindUnsignedBlockCompressed4,
	cudaChannelFormatKindSignedBlockCompressed4,
	cudaChannelFormatKindUnsignedBlockCompressed5,
	cudaChannelFormatKindSignedBlockCompressed5,
	cudaChannelFormatKindUnsignedBlockCompressed6H,
	cudaChannelFormatKindSignedBlockCompressed6H,
	cudaChannelFormatKindUnsignedBlockCompressed7,
	cudaChannelFormatKindUnsignedBlockCompressed7SRGB,

	cudaChannelFormatKindUnsignedNormalized1010102 = 31,
};

struct cudaChannelFormatDesc {
	int x;
	int y;
	int z;
	int w;
	enum cudaChannelFormatKind f;
};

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
	cudaEventDisableTiming = 2,
	cudaEventInterprocess = 4
};
typedef enum cudaEventFlags cudaEventFlags;

/* The wait flags of cudaStreamWaitEvent. */
enum cudaEventWaitFlags {
	cudaEventWaitDefault = 0
};
typedef enum cudaEventWaitFlags cudaEventWaitFlags;

/* Default occupancy calculation and the opt-out from caching override. */
#define cudaOccupancyDefault 0x00
#define cudaOccupancyDisableCachingOverride 0x01

/* The flags of cudaSetDeviceFlags: how a thread waits for the device. */
enum cudaDeviceFlags {
	cudaDeviceScheduleAuto = 0x00,
	cudaDeviceScheduleSpin = 0x01,
	cudaDeviceScheduleYield = 0x02,
	cudaDeviceScheduleBlockingSync = 0x04,
	cudaDeviceMapHost = 0x08,
	cudaDeviceLmemResizeToMax = 0x10
};
typedef enum cudaDeviceFlags cudaDeviceFlags;

/* The attach flags of cudaMallocManaged. */
#define cudaMemAttachGlobal 0x01
#define cudaMemAttachHost 0x02
#define cudaMemAttachSingle 0x04

/* The flags of cudaHostAlloc. */
#define cudaHostAllocDefault 0x00
#define cudaHostAllocPortable 0x01
#define cudaHostAllocMapped 0x02
#define cudaHostAllocWriteCombined 0x04

/* The flags of cudaHostRegister. */
enum cudaHostRegisterFlags {
	cudaHostRegisterDefault = 0x00,
	cudaHostRegisterPortable = 0x01,
	cudaHostRegisterMapped = 0x02,
	cudaHostRegisterIoMemory = 0x04,
	cudaHostRegisterReadOnly = 0x08
};
typedef enum cudaHostRegisterFlags cudaHostRegisterFlags;

/* The attributes of a device cudaDeviceGetAttribute answers.  The values
 * are the ones the public CUDA Runtime API reference documents; an attribute
 * of the reference that is not listed here is asked of the runtime as its
 * number, and the runtime says that it does not report it. */
enum cudaDeviceAttr {
	cudaDevAttrMaxThreadsPerBlock = 1,
	cudaDevAttrMaxBlockDimX = 2,
	cudaDevAttrMaxBlockDimY = 3,
	cudaDevAttrMaxBlockDimZ = 4,
	cudaDevAttrMaxGridDimX = 5,
	cudaDevAttrMaxGridDimY = 6,
	cudaDevAttrMaxGridDimZ = 7,
	cudaDevAttrMaxSharedMemoryPerBlock = 8,
	cudaDevAttrWarpSize = 10,
	cudaDevAttrMultiProcessorCount = 16,
	cudaDevAttrIntegrated = 18,
	cudaDevAttrPciBusId = 33,
	cudaDevAttrPciDeviceId = 34,
	cudaDevAttrPciDomainId = 50,
	cudaDevAttrComputeCapabilityMajor = 75,
	cudaDevAttrComputeCapabilityMinor = 76,
	cudaDevAttrCooperativeLaunch = 95,
	cudaDevAttrMaxSharedMemoryPerBlockOptin = 97,
	cudaDevAttrVirtualMemoryManagementSupported = 102
};
typedef enum cudaDeviceAttr cudaDeviceAttr;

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
	char luid[8];
	unsigned int luidDeviceNodeMask;
	int luidSameDeviceGroup;
	int pciBusID;
	int pciDeviceID;
	int pciDomainID;
	/* The most dynamic shared memory a block can opt in to (the driver's
	 * attribute of that name); the last field, after the reference's
	 * order. */
	size_t sharedMemPerBlockOptin;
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

/* What a pointer is: memory the library made on the device or on the host
 * (cudaMemoryTypeHost), memory it does not know, and managed memory (which
 * this runtime does not make). */
enum cudaMemoryType {
	cudaMemoryTypeUnregistered = 0,
	cudaMemoryTypeHost = 1,
	cudaMemoryTypeDevice = 2,
	cudaMemoryTypeManaged = 3
};
typedef enum cudaMemoryType cudaMemoryType;

/* The device ordinal of memory that belongs to no device. */
#define cudaInvalidDeviceId (-2)

/* What cudaPointerGetAttributes tells of a pointer. */
struct cudaPointerAttributes {
	enum cudaMemoryType type;
	int device;
	void *devicePointer;
	void *hostPointer;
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

/* What a graph node is. */
enum cudaGraphNodeType {
	cudaGraphNodeTypeKernel = 0,
	cudaGraphNodeTypeMemcpy = 1,
	cudaGraphNodeTypeMemset = 2,
	cudaGraphNodeTypeHost = 3,
	cudaGraphNodeTypeGraph = 4,
	cudaGraphNodeTypeEmpty = 5,
	cudaGraphNodeTypeWaitEvent = 6,
	cudaGraphNodeTypeEventRecord = 7,
	cudaGraphNodeTypeExtSemaphoreSignal = 8,
	cudaGraphNodeTypeExtSemaphoreWait = 9,
	cudaGraphNodeTypeMemAlloc = 10,
	cudaGraphNodeTypeMemFree = 11
};

/* What cudaGraphExecUpdate reports. */
enum cudaGraphExecUpdateResult {
	cudaGraphExecUpdateSuccess = 0,
	cudaGraphExecUpdateError = 1,
	cudaGraphExecUpdateErrorTopologyChanged = 2,
	cudaGraphExecUpdateErrorNodeTypeChanged = 3,
	cudaGraphExecUpdateErrorFunctionChanged = 4,
	cudaGraphExecUpdateErrorParametersChanged = 5,
	cudaGraphExecUpdateErrorNotSupported = 6,
	cudaGraphExecUpdateErrorUnsupportedFunctionChange = 7,
	cudaGraphExecUpdateErrorAttributesChanged = 8
};

/* The result of cudaGraphExecUpdate and the nodes that caused it. */
struct cudaGraphExecUpdateResultInfo {
	enum cudaGraphExecUpdateResult result;
	cudaGraphNode_t errorNode;
	cudaGraphNode_t errorFromNode;
};
typedef struct cudaGraphExecUpdateResultInfo cudaGraphExecUpdateResultInfo;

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
