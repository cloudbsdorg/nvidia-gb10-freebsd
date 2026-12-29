/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda.h> - cuda-native SDK: the Driver API subset implemented by
 * libcuda(3).  Numeric ABI values come from NVIDIA's public Driver API
 * reference, not from a CUDA toolkit header.
 */
#ifndef CUDA_NATIVE_CUDA_H_
#define CUDA_NATIVE_CUDA_H_

/* FreeBSD uses the default C calling convention. */
#define CUDAAPI

#include <stddef.h>
#include <stdint.h>

/*
 * In an SDK tree, mksdk.sh writes cuda_native_libdevice.h beside this file:
 * it refuses a CUDA compile by a clang whose major is not the one the
 * libdevice of this --cuda-path was built by, naming the --cuda-path to use
 * or the majors the SDK has (cuda-native-toolchain(7)).  clang includes this
 * header in every CUDA compile, before it links libdevice.
 */
#if defined(__has_include)
#if __has_include("cuda_native_libdevice.h")
#include "cuda_native_libdevice.h"
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* API level the headers follow: CUDA 13.0 (major * 1000 + minor * 10). */
#define CUDA_VERSION 13000

/* Our own release, major * 10000 + minor * 100 + patch: 0.1.0. */
#define CUDA_NATIVE_VERSION 100

/* Fixed-width integer types of the Driver API. */
typedef uint32_t cuuint32_t;
typedef uint64_t cuuint64_t;

/* One ABI table supplies both CUresult and the driver error strings. */ \
#define CUDA_NATIVE_DRIVER_RESULTS(ENTRY) \
	ENTRY(CUDA_SUCCESS, 0, \
	    "The operation completed successfully.") \
	ENTRY(CUDA_ERROR_INVALID_VALUE, 1, \
	    "An argument or option has an invalid value.") \
	ENTRY(CUDA_ERROR_OUT_OF_MEMORY, 2, \
	    "The operation could not allocate enough memory.") \
	ENTRY(CUDA_ERROR_NOT_INITIALIZED, 3, \
	    "The driver has not been initialized with cuInit.") \
	ENTRY(CUDA_ERROR_DEINITIALIZED, 4, \
	    "The driver is shutting down.") \
	ENTRY(CUDA_ERROR_NO_DEVICE, 100, \
	    "No usable compute device is available.") \
	ENTRY(CUDA_ERROR_INVALID_DEVICE, 101, \
	    "The device ordinal or handle is not valid.") \
	ENTRY(CUDA_ERROR_INVALID_IMAGE, 200, \
	    "The module image is not valid.") \
	ENTRY(CUDA_ERROR_INVALID_CONTEXT, 201, \
	    "The context is absent, inactive, or not valid.") \
	ENTRY(CUDA_ERROR_ALREADY_MAPPED, 208, \
	    "Part of the range is mapped already.") \
	ENTRY(CUDA_ERROR_NO_BINARY_FOR_GPU, 209, "No compatible device image was found.") \
	ENTRY(CUDA_ERROR_NOT_MAPPED, 211, \
	    "No memory is mapped in the range.") \
	ENTRY(CUDA_ERROR_INVALID_PTX, 218, \
	    "The PTX text is not valid.") \
	ENTRY(CUDA_ERROR_JIT_COMPILER_NOT_FOUND, 221, \
	    "The PTX compiler is not installed: install it or set CUDA_NATIVE_PTX_COMPILER.") \
	ENTRY(CUDA_ERROR_UNSUPPORTED_EXEC_AFFINITY, 224, "Execution affinity is unavailable.") \
	ENTRY(CUDA_ERROR_FILE_NOT_FOUND, 301, \
	    "The requested file does not exist.") \
	ENTRY(CUDA_ERROR_OPERATING_SYSTEM, 304, \
	    "An operating system call failed.") \
	ENTRY(CUDA_ERROR_INVALID_HANDLE, 400, \
	    "The handle is not valid.") \
	ENTRY(CUDA_ERROR_NOT_FOUND, 500, \
	    "The requested symbol or object was not found.") \
	ENTRY(CUDA_ERROR_NOT_READY, 600, \
	    "The asynchronous work is not complete yet.") \
	ENTRY(CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES, 701, \
	    "The launch asks for more resources than the device has.") \
	ENTRY(CUDA_ERROR_LAUNCH_TIMEOUT, 702, \
	    "The launch did not finish in time.") \
	ENTRY(CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE, 708, \
	    "The primary context is already active.") \
	ENTRY(CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED, 712, \
	    "Part of the host memory is registered already.") \
	ENTRY(CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED, 713, \
	    "The host memory is not registered.") \
	ENTRY(CUDA_ERROR_LAUNCH_FAILED, 719, \
	    "The launch failed.") \
	ENTRY(CUDA_ERROR_NOT_SUPPORTED, 801, \
	    "The requested operation is not supported by this provider.") \
	ENTRY(CUDA_ERROR_UNKNOWN, 999, \
	    "The driver reported an unknown error.")

#define CUDA_NATIVE_RESULT_CODE(name, code, text) name = code,
typedef enum CUresult_enum {
	CUDA_NATIVE_DRIVER_RESULTS(CUDA_NATIVE_RESULT_CODE)
} CUresult;
#undef CUDA_NATIVE_RESULT_CODE

typedef int CUdevice;
typedef struct CUctx_st *CUcontext;

/* A device address: the address of an allocation in the GPU's address
 * space.  The value is the one the resource manager reserves for the
 * allocation; libcuda(3) says which one it is. */
typedef unsigned long long CUdeviceptr;

/* Context creation and primary context flags. The native providers
 * currently implement the automatic scheduling policy. */
typedef enum CUctx_flags_enum {
	CU_CTX_SCHED_AUTO = 0x00,
	CU_CTX_SCHED_SPIN = 0x01,
	CU_CTX_SCHED_YIELD = 0x02,
	CU_CTX_SCHED_BLOCKING_SYNC = 0x04,
	CU_CTX_MAP_HOST = 0x08,
	CU_CTX_LMEM_RESIZE_TO_MAX = 0x10,
	CU_CTX_COREDUMP_ENABLE = 0x20,
	CU_CTX_SYNC_MEMOPS = 0x40
} CUctx_flags;

/* Flags of cuMemHostAlloc.  Only zero is implemented: the memory handed
 * out is ordinary system memory, not write-combining and not
 * cache-mapped. */
#define CU_MEMHOSTALLOC_PORTABLE	0x01
#define CU_MEMHOSTALLOC_DEVICEMAP	0x02
#define CU_MEMHOSTALLOC_WRITECOMBINED	0x04
#define CU_MEMHOSTALLOC_CACHEMAPPED	0x08

typedef struct CUuuid_st {
	char bytes[16];
} CUuuid;

typedef enum CUdevice_attribute_enum {
	CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK = 1,
	CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK = 8,
	CU_DEVICE_ATTRIBUTE_WARP_SIZE = 10,
	CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT = 16,
	CU_DEVICE_ATTRIBUTE_INTEGRATED = 18,
	CU_DEVICE_ATTRIBUTE_PCI_BUS_ID = 33,
	CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID = 34,
	CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID = 50,
	CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR = 75,
	CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR = 76,
	CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS = 88,
	CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH = 95,
	CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN = 97,
	CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS_USES_HOST_PAGE_TABLES = 100,
	CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED = 102
} CUdevice_attribute;

typedef enum CUdriverProcAddressQueryResult_enum {
	CU_GET_PROC_ADDRESS_SUCCESS = 0,
	CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND = 1,
	CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT = 2
} CUdriverProcAddressQueryResult;

typedef enum CUdriverProcAddress_flags_enum {
	CU_GET_PROC_ADDRESS_DEFAULT = 0,
	CU_GET_PROC_ADDRESS_LEGACY_STREAM = 1,
	CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM = 2
} CUdriverProcAddress_flags;

CUresult cuInit(unsigned int flags);
CUresult cuDriverGetVersion(int *driverVersion);

/* Public Driver API peer link attributes. */
typedef enum CUdevice_P2PAttribute_enum {
	CU_DEVICE_P2P_ATTRIBUTE_PERFORMANCE_RANK = 1,
	CU_DEVICE_P2P_ATTRIBUTE_ACCESS_SUPPORTED = 2,
	CU_DEVICE_P2P_ATTRIBUTE_NATIVE_ATOMIC_SUPPORTED = 3,
	CU_DEVICE_P2P_ATTRIBUTE_CUDA_ARRAY_ACCESS_SUPPORTED = 4,
	CU_DEVICE_P2P_ATTRIBUTE_ACCESS_ACCESS_SUPPORTED =
	    CU_DEVICE_P2P_ATTRIBUTE_CUDA_ARRAY_ACCESS_SUPPORTED,
	CU_DEVICE_P2P_ATTRIBUTE_ONLY_PARTIAL_NATIVE_ATOMIC_SUPPORTED = 5
} CUdevice_P2PAttribute;

CUresult cuDeviceGetPCIBusId(char *pciBusId, int len, CUdevice dev);
CUresult cuDeviceGetByPCIBusId(CUdevice *device, const char *pciBusId);
CUresult cuDeviceCanAccessPeer(int *canAccessPeer, CUdevice dev, CUdevice peerDev);
CUresult cuDeviceGetP2PAttribute(int *value, CUdevice_P2PAttribute attrib,
    CUdevice srcDevice, CUdevice dstDevice);
CUresult cuDeviceGetCount(int *count);
CUresult cuDeviceGet(CUdevice *device, int ordinal);
CUresult cuDeviceGetName(char *name, int len, CUdevice dev);
CUresult cuDeviceGetUuid(CUuuid *uuid, CUdevice dev);
CUresult cuDeviceGetUuid_v2(CUuuid *uuid, CUdevice dev);
CUresult cuDeviceTotalMem(size_t *bytes, CUdevice dev);
CUresult cuDeviceGetAttribute(int *pi, CUdevice_attribute attrib, CUdevice dev);

CUresult cuDevicePrimaryCtxSetFlags(CUdevice dev, unsigned int flags);
CUresult cuDevicePrimaryCtxGetState(CUdevice dev, unsigned int *flags, int *active);
CUresult cuCtxPushCurrent(CUcontext ctx);
CUresult cuCtxPopCurrent(CUcontext *pctx);
CUresult cuDevicePrimaryCtxRetain(CUcontext *pctx, CUdevice dev);
CUresult cuDevicePrimaryCtxReset(CUdevice dev);
CUresult cuDevicePrimaryCtxRelease(CUdevice dev);
CUresult cuCtxGetCurrent(CUcontext *pctx);
CUresult cuCtxSetCurrent(CUcontext ctx);
CUresult cuCtxGetDevice(CUdevice *device);
CUresult cuCtxSetFlags(unsigned int flags);
CUresult cuCtxGetFlags(unsigned int *flags);
CUresult cuCtxGetApiVersion(CUcontext ctx, unsigned int *version);
CUresult cuCtxGetId(CUcontext ctx, unsigned long long *ctxId);
CUresult cuCtxCreate(CUcontext *pctx, unsigned int flags, CUdevice dev);
CUresult cuCtxDestroy(CUcontext ctx);
CUresult cuCtxSynchronize(void);

CUresult cuMemAllocPitch(CUdeviceptr *dptr, size_t *pPitch,
    size_t WidthInBytes, size_t Height, unsigned int ElementSizeBytes);
CUresult cuMemAlloc(CUdeviceptr *dptr, size_t bytesize);
CUresult cuMemFree(CUdeviceptr dptr);
CUresult cuMemAllocHost(void **pp, size_t bytesize);
CUresult cuMemHostAlloc(void **pp, size_t bytesize, unsigned int flags);
CUresult cuMemFreeHost(void *p);
CUresult cuMemGetAddressRange(CUdeviceptr *pbase, size_t *psize,
    CUdeviceptr dptr);
CUresult cuMemHostGetFlags(unsigned int *pFlags, void *p);
CUresult cuMemcpy(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount);
CUresult cuMemHostGetDevicePointer(CUdeviceptr *pdptr, void *p, unsigned int Flags);
CUresult cuMemcpyHtoD(CUdeviceptr dstDevice, const void *srcHost,
    size_t ByteCount);
CUresult cuMemcpyDtoH(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount);
CUresult cuMemcpyDtoD(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
    size_t ByteCount);
CUresult cuMemsetD8(CUdeviceptr dstDevice, unsigned char ui, size_t N);
CUresult cuMemsetD32(CUdeviceptr dstDevice, unsigned int ui, size_t N);
CUresult cuMemGetInfo(size_t *free, size_t *total);

/* Modules and kernels.  The module image is PTX text; see libcuda(3). */
typedef struct CUmod_st *CUmodule;
typedef struct CUfunc_st *CUfunction;
typedef struct CUstream_st *CUstream;
typedef struct CUevent_st *CUevent;

/* Flags of cuStreamCreate: a non-blocking stream does not synchronize with
 * the default stream. */
typedef enum CUstream_flags_enum {
	CU_STREAM_DEFAULT = 0x0,
	CU_STREAM_NON_BLOCKING = 0x1
} CUstream_flags;

/* Flags of cuEventCreate.  The interprocess flag is not implemented. */
typedef enum CUevent_flags_enum {
	CU_EVENT_DEFAULT = 0x0,
	CU_EVENT_BLOCKING_SYNC = 0x1,
	CU_EVENT_DISABLE_TIMING = 0x2,
	CU_EVENT_INTERPROCESS = 0x4
} CUevent_flags;

/* Flags of cuStreamWaitEvent. */
typedef enum CUevent_wait_flags_enum {
	CU_EVENT_WAIT_DEFAULT = 0x0
} CUevent_wait_flags;

/* The priorities of a stream: a lower number is a higher priority, and the
 * range is the one cuCtxGetStreamPriorityRange reports. */
#define CU_STREAM_PRIORITY_LEAST 0
#define CU_STREAM_PRIORITY_GREATEST (-1)

/* Streams and events.  A stream runs the work queued on it in order; the
 * work of two streams is ordered only by an event (cuStreamWaitEvent). */
CUresult cuStreamCreate(CUstream *phStream, unsigned int flags);
CUresult cuStreamCreateWithPriority(CUstream *phStream, unsigned int flags,
    int priority);
CUresult cuStreamDestroy(CUstream hStream);
CUresult cuStreamSynchronize(CUstream hStream);
typedef enum CUstreamCaptureMode_enum {
	CU_STREAM_CAPTURE_MODE_GLOBAL = 0,
	CU_STREAM_CAPTURE_MODE_THREAD_LOCAL = 1,
	CU_STREAM_CAPTURE_MODE_RELAXED = 2
} CUstreamCaptureMode;

typedef enum CUevent_record_flags_enum {
	CU_EVENT_RECORD_DEFAULT = 0,
	CU_EVENT_RECORD_EXTERNAL = 1
} CUevent_record_flags;

CUresult cuThreadExchangeStreamCaptureMode(CUstreamCaptureMode *mode);
CUresult cuEventRecordWithFlags(CUevent hEvent, CUstream hStream,
    unsigned int flags);

typedef enum CUstreamCaptureStatus_enum {
	CU_STREAM_CAPTURE_STATUS_NONE = 0,
	CU_STREAM_CAPTURE_STATUS_ACTIVE = 1,
	CU_STREAM_CAPTURE_STATUS_INVALIDATED = 2
} CUstreamCaptureStatus;

CUresult cuStreamGetId(CUstream hStream, unsigned long long *streamId);
CUresult cuStreamIsCapturing(CUstream hStream, CUstreamCaptureStatus *captureStatus);
CUresult cuStreamGetCtx(CUstream hStream, CUcontext *pctx);
CUresult cuStreamGetFlags(CUstream hStream, unsigned int *flags);
CUresult cuStreamGetPriority(CUstream hStream, int *priority);
CUresult cuStreamQuery(CUstream hStream);
CUresult cuStreamWaitEvent(CUstream hStream, CUevent hEvent,
    unsigned int flags);
CUresult cuCtxGetStreamPriorityRange(int *leastPriority,
    int *greatestPriority);
CUresult cuEventCreate(CUevent *phEvent, unsigned int flags);
CUresult cuEventDestroy(CUevent hEvent);
CUresult cuEventRecord(CUevent hEvent, CUstream hStream);
CUresult cuEventSynchronize(CUevent hEvent);
CUresult cuEventQuery(CUevent hEvent);
CUresult cuEventElapsedTime(float *pMilliseconds, CUevent hStart,
    CUevent hEnd);

typedef enum CUjit_option_enum {
	CU_JIT_MAX_REGISTERS = 0,
	CU_JIT_THREADS_PER_BLOCK = 1,
	CU_JIT_WALL_TIME = 2,
	CU_JIT_INFO_LOG_BUFFER = 3,
	CU_JIT_INFO_LOG_BUFFER_SIZE_BYTES = 4,
	CU_JIT_ERROR_LOG_BUFFER = 5,
	CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES = 6,
	CU_JIT_OPTIMIZATION_LEVEL = 7,
	CU_JIT_TARGET_FROM_CUCONTEXT = 8,
	CU_JIT_TARGET = 9,
	CU_JIT_FALLBACK_STRATEGY = 10
} CUjit_option;

/* The "extra" launch form: a packed parameter buffer and its size. */
#define CU_LAUNCH_PARAM_END ((void *)0x00)
#define CU_LAUNCH_PARAM_BUFFER_POINTER ((void *)0x01)
#define CU_LAUNCH_PARAM_BUFFER_SIZE ((void *)0x02)

/* Deprecated per-function launch state. Reconfigure after cuLaunchKernel. */
CUresult cuParamSetSize(CUfunction f, unsigned int bytes);
CUresult cuParamSeti(CUfunction f, int offset, unsigned int value);
CUresult cuParamSetf(CUfunction f, int offset, float value);
CUresult cuParamSetv(CUfunction f, int offset, void *src, unsigned int bytes);
CUresult cuFuncSetBlockShape(CUfunction f, int x, int y, int z);
CUresult cuFuncSetSharedSize(CUfunction f, unsigned int bytes);
CUresult cuLaunch(CUfunction f);
CUresult cuLaunchGrid(CUfunction f, int width, int height);
/* The count query rejects NULL first (CUDA_ERROR_INVALID_VALUE).
 * All three calls require cuInit (CUDA_ERROR_NOT_INITIALIZED) and a live
 * current context (CUDA_ERROR_INVALID_CONTEXT). Wait for reset to finish.
 * Repeated starts or stops have no effect. The current context's count
 * saturates at ULLONG_MAX. Reset or final release clears it and stops
 * collection. Pass writable count storage. */
CUresult cuProfilerStart(void);
CUresult cuProfilerStop(void);
CUresult cudaNativeProfileLaunchCount(unsigned long long *count);
CUresult cuLaunchKernel(CUfunction f, unsigned int gridDimX,
    unsigned int gridDimY, unsigned int gridDimZ, unsigned int blockDimX,
    unsigned int blockDimY, unsigned int blockDimZ,
    unsigned int sharedMemBytes, CUstream hStream, void **kernelParams,
    void **extra);

CUresult cuGetErrorName(CUresult error, const char **pStr);
CUresult cuGetErrorString(CUresult error, const char **pStr);
CUresult cuGetProcAddress(const char *symbol, void **pfn, int cudaVersion,
    cuuint64_t flags);
CUresult cuGetProcAddress_v2(const char *symbol, void **pfn, int cudaVersion,
    cuuint64_t flags, CUdriverProcAddressQueryResult *symbolStatus);
#define cuGetProcAddress cuGetProcAddress_v2

/* The calls that need the types above. */
#include "cuda_native/cuda_vmm.h"
#include "cuda_native/cuda_ptr.h"
#include "cuda_native/cuda_kernel.h"
#include "cuda_native/cuda_graph.h"

/* Why the first initialization attempt of the process failed.  The reason is
 * one of the cuda-native extensions: it tells a caller what the library could
 * not do, so the caller does not have to guess from a generic error value.
 * The reason of an initialization that succeeded is CUDA_NATIVE_INIT_OK.
 * Before any initialization is attempted the reason is
 * CUDA_NATIVE_INIT_NOT_ATTEMPTED, which is not a success. */
typedef enum cudaNativeInitReason_enum {
	/* The initialization succeeded. */
	CUDA_NATIVE_INIT_OK = 0,
	/* The selected backend names no registered provider. */
	CUDA_NATIVE_INIT_UNKNOWN_PROVIDER,
	/* More devices are selected than the library exposes. */
	CUDA_NATIVE_INIT_DEVICE_LIMIT,
	/* The provider could not discover its devices. */
	CUDA_NATIVE_INIT_PROVIDER_UNSUPPORTED,
	/* The provider reports more devices than the registry holds. */
	CUDA_NATIVE_INIT_PROVIDER_DEVICE_LIMIT,
	/* The provider failed for another reason. */
	CUDA_NATIVE_INIT_PROVIDER_ERROR,
	/* No initialization was attempted yet.  The value is last so that
	 * the values before it keep their numbers. */
	CUDA_NATIVE_INIT_NOT_ATTEMPTED
} cudaNativeInitReason;

/* cuda-native extensions; these queries do not initialize a provider. */
const char *cudaNativeGetBackendName(void);
const char *cudaNativeDefaultBackend(void);
int cudaNativeProviderKnown(const char *name);
unsigned cudaNativeProviderCount(void);
const char *cudaNativeProviderName(unsigned index);
int cudaNativeProviderTakesFakeProfiles(const char *name);
const char *cudaNativeProviderInUse(void);
int cudaNativeProviderHint(const char *name, char *buffer, size_t size);
int cudaNativeFakeProfileKnown(const char *name, size_t length);
unsigned cudaNativeFakeProfileCount(void);
const char *cudaNativeFakeProfileName(unsigned index);
const char *cudaNativeFakeProfileDefault(void);
cudaNativeInitReason cudaNativeInitFailureReason(void);
/* The reason of the last failure of the calling thread that named one, or
 * an empty string when there is none.  The reason is per thread: a failure
 * in one thread never names the failure of another. */
const char *cudaNativeFailureReason(void);

#ifdef __cplusplus
}
#endif

#endif /* CUDA_NATIVE_CUDA_H_ */
