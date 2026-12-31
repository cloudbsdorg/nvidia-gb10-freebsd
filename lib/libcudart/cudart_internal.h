/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The internal state of the native CUDA runtime.  The runtime answers the
 * Runtime API from the Driver API of libcuda; the declarations here are the
 * state both parts share.
 */
#ifndef CUDART_INTERNAL_H_
#define CUDART_INTERNAL_H_

#include <stddef.h>

#include <cuda.h>
#include <cuda_runtime_api.h>

#include "cudart_driver.h"

/* The number of devices the runtime keeps state for.  It is the limit the
 * driver registry holds, so the runtime never has more devices than the
 * driver exposes. */
#define CUDART_MAX_DEVICES 64

/* The fat binaries and the kernels the registration contract holds. */
#define CUDART_MAX_FATBINS 64
#define CUDART_MAX_KERNELS 1024

/* The release of the runtime, as numbers.  They come from the one macro
 * the driver header carries, so the text and the numbers cannot disagree. */
#define CUDART_VERSION_MAJOR (CUDA_NATIVE_VERSION / 10000)
#define CUDART_VERSION_MINOR ((CUDA_NATIVE_VERSION % 10000) / 100)
#define CUDART_VERSION_PATCH (CUDA_NATIVE_VERSION % 100)

/* The error of the calling thread, and the reason of it.  The reason names
 * what the runtime could not do; it is set with the error and read with
 * it. */
void cudart_error_set(cudaError_t error, const char *reason);
cudaError_t cudart_error_last(void);
cudaError_t cudart_error_peek(void);
const char *cudart_error_reason(void);

/* The sticky errors: the codes that leave the context unusable, the one the
 * process holds, and its clearing (cudaDeviceReset). */
int cudart_error_is_sticky(cudaError_t error);
cudaError_t cudart_sticky_get(void);
void cudart_sticky_clear(void);

/* Record a failure and hand its code back to the caller. */
static inline cudaError_t
cudart_fail(cudaError_t error, const char *reason)
{
	cudart_error_set(error, reason);
	return (error);
}

/* The runtime's code for a driver code, and a failure built from a driver
 * call: the code of the driver result and a reason made of what the runtime
 * tried and what the driver said. */
cudaError_t cudart_driver_error(CUresult result);
cudaError_t cudart_driver_fail(CUresult result, const char *what);

/* Make the calling thread's device current, retaining its primary context
 * when the thread has none.  The device the thread works on comes back. */
cudaError_t cudart_context_ensure(int *device);
int cudart_selected_device_ordinal(void);
int cudart_default_device_ordinal(void);
CUresult cudart_device_bind(int device, const char **reason);
cudaError_t cudart_device_select_default(int count);
/* Unload the modules the runtime loaded on a device, and forget the kernels
 * it resolved there; the primary context of the device is about to go. */
void cudart_modules_drop_device(int device);
/* The bytes from an address to the end of the device allocation that holds
 * it, or 0 (cudart_memory.c). */
size_t cudart_allocation_span(const void *pointer);
/* The flags of a device go back to their default (cudart_attribute.c). */
void cudart_device_flags_reset(int device);
/* Forget the device allocations of a device. */
void cudart_memory_drop_device(int device);

/* The work queued before a call on its stream is done (cudart_memory.c). */
cudaError_t cudart_stream_order(cudaStream_t stream);

/* The driver: initialized once per process. */
CUresult cudart_driver_init(void);
/* The driver, initialized, with the runtime's own error for a driver that
 * cannot start. */
cudaError_t cudart_driver_ready(void);
/* The number of devices the driver exposes. */
cudaError_t cudart_device_count(int *count);

/*
 * What the scan of a fat binary container found.  The container is either
 * the OffloadBinary container clang's CUDA driver builds with this SDK's
 * fatbinary (LLVM OffloadBinary, version 2), or the older text container.
 * The PTX image is named by its offset and length in the bytes scanned; it
 * is the first PTX member written for the nvptx64 triple.  A member of
 * another triple, or that is not PTX, is skipped; the reason kept is the
 * first of the strongest kind (not being PTX is the weakest).  A member of an offload kind other than CUDA is refused by the reader.
 */
/* One compiled member the runtime can load: a cuda-native cubin for the
 * architecture sm (the number of sm_120 or sm_120a), and where its bytes
 * are in the container. */
#define CUDART_MAX_CUBINS 16
#define CUDART_MEMBER_SUMMARY_MAX 192
struct cudart_cubin_ref {
	unsigned sm;
	size_t offset;
	size_t length;
};

/* One PTX member: where it is in the container and the capability it is for. */
#define CUDART_MAX_PTX 8
#define CUDART_REASON_BYTES 1024
struct cudart_ptx_ref {
	size_t offset;
	size_t length;
	unsigned sm;
	char suffix;
};

struct cudart_container_info {
	unsigned members;
	/* Every PTX member the runtime can use, in the order of the container (the PTX of a target it cannot read is not one of them),
	 * and the first of them in the fields below. */
	unsigned ptx_count;
	struct cudart_ptx_ref ptx[CUDART_MAX_PTX];
	size_t ptx_offset;
	size_t ptx_length;
	/* The capability the PTX is for (the number of sm_75: 75) and its
	 * suffix (a or f, or 0); zero when the container does not say. */
	unsigned ptx_sm;
	char ptx_suffix;
	/* The compiled members that are cuda-native cubins, in the order of
	 * the container, and a line that names every member, for the
	 * refusal that lists them. */
	unsigned cubin_count;
	struct cudart_cubin_ref cubins[CUDART_MAX_CUBINS];
	char summary[CUDART_MEMBER_SUMMARY_MAX];
	unsigned skipped;
	int skip_weak;
	char skip_reason[128];
	/* The reason of a refusal; empty when the scan succeeded. */
	char error[128];
};

/*
 * Scan the OffloadBinary container in the size bytes at data.  Every offset
 * and size the container holds is checked against size; nothing is read
 * past it.  Returns 0, or -1 with info->error naming the refusal.
 */
int cudart_offload_scan(const void *data, size_t size,
    struct cudart_container_info *info);

#ifdef CUDA_NATIVE_TESTING
/* Test hooks: the cap on the PTX image of a member (a cap of zero takes no
 * image) and its reset to the default. */
void cudart_test_set_ptx_limit(unsigned long limit);
void cudart_test_reset_ptx_limit(void);
#endif

/* The trace of the registration and launch calls (cudart_trace.c); the
 * variable that turns it on is documented in libcudart(3). */
void cudart_trace_fatbin(unsigned members);
void cudart_trace_refused(const char *reason);
void cudart_trace_function(const char *event, const char *name,
    int with_handle);
void cudart_trace_handle(const char *event, const void *handle);
void cudart_trace_launch(int status);

/* The registration table of the clang registration contract. */
const char *cudart_kernel_lookup(const void *host_stub);
unsigned cudart_kernel_count(void);
int cudart_kernel_name_at(unsigned index, char *buffer, size_t size);
/* The driver function of a registered kernel on a device: the module of its
 * fat binary is loaded on the first use and the function resolved on the
 * first use, with the context of the device current. */
cudaError_t cudart_kernel_function(const void *host_stub, int device,
    CUfunction *function);

#endif
