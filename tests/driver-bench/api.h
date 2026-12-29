// SPDX-License-Identifier: BSD-2-Clause
#include <stddef.h>
// Public CUDA driver ABI subset for 64-bit hosts.
typedef unsigned long long device_ptr;
typedef void *handle;
// CUDA Driver API, CUlaunchConfig (LP64).
typedef struct {
	unsigned gridDimX, gridDimY, gridDimZ;
	unsigned blockDimX, blockDimY, blockDimZ;
	unsigned sharedMemBytes;
	handle hStream;
	struct CUlaunchAttribute_st *attrs;
	unsigned numAttrs;
} CUlaunchConfig;

_Static_assert(sizeof(CUlaunchConfig) == 56, "CUDA launch configuration size");
#define FIELD(member, offset) \
	_Static_assert(offsetof(CUlaunchConfig, member) == offset, #member)
FIELD(gridDimX, 0);
FIELD(gridDimY, 4);
FIELD(gridDimZ, 8);
FIELD(blockDimX, 12);
FIELD(blockDimY, 16);
FIELD(blockDimZ, 20);
FIELD(sharedMemBytes, 24);
FIELD(hStream, 32);
FIELD(attrs, 40);
FIELD(numAttrs, 48);
#undef FIELD

enum { not_ready = 600, ptx_input = 1, disable_timing = 2 };
#define API(X)                                                                 \
	X(cuInit, (unsigned))                                                  \
	X(cuDeviceGet, (int *, int))                                           \
	X(cuDeviceGetByPCIBusId, (int *, const char *))                         \
	X(cuDeviceGetName, (char *, int, int))                                 \
	X(cuDeviceGetPCIBusId, (char *, int, int))                             \
	X(cuDevicePrimaryCtxRetain, (handle *, int))                           \
	X(cuCtxSetCurrent, (handle))                                           \
	X(cuDevicePrimaryCtxRelease_v2, (int))                                 \
	X(cuLinkCreate_v2, (unsigned, int *, void **, handle *))               \
	X(cuLinkAddData_v2, (handle, int, void *, size_t, const char *,        \
			     unsigned, int *, void **))                        \
	X(cuLinkComplete, (handle, void **, size_t *))                         \
	X(cuLinkDestroy, (handle))                                             \
	X(cuModuleLoadData, (handle *, const void *))                          \
	X(cuModuleGetFunction, (handle *, handle, const char *))               \
	X(cuMemAlloc_v2, (device_ptr *, size_t))                               \
	X(cuMemFree_v2, (device_ptr))                                          \
	X(cuMemcpyHtoD_v2, (device_ptr, const void *, size_t))                 \
	X(cuMemcpyDtoH_v2, (void *, device_ptr, size_t))                       \
	X(cuMemcpyDtoD_v2, (device_ptr, device_ptr, size_t))                   \
	X(cuEventCreate, (handle *, unsigned))                                 \
	X(cuEventRecord, (handle, handle))                                     \
	X(cuEventQuery, (handle))                                              \
	X(cuEventDestroy_v2, (handle))                                         \
	X(cuLaunchKernelEx, (const CUlaunchConfig *, handle, void **, void **))
