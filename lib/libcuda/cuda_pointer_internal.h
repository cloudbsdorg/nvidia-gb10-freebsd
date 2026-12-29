/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_pointer_internal.h - what the registry tells about a pointer: the
 * allocation that holds it, as a copy the caller reads without the lock.
 */
#ifndef CUDA_NATIVE_CUDA_POINTER_INTERNAL_H_
#define CUDA_NATIVE_CUDA_POINTER_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include "cuda_internal.h"

typedef struct cuda_pointer_info {
	struct CUctx_st *context;
	/* The ordinal of its device, copied while the registry held it. */
	int ordinal;
	/* Host memory: made by cuMemHostAlloc or registered with
	 * cuMemHostRegister. */
	int host;
	int sync_memops;
	/* The address that was asked about is a host address. */
	int by_host_address;
	/* The range of the allocation as the address that was asked about
	 * names it (a device address, or a host address) and its size. */
	uint64_t base;
	size_t bytes;
	/* The device address of the first byte, or 0 when the device cannot
	 * address it (registered memory), and the host address of the first
	 * byte, or 0 for device memory. */
	uint64_t device_base;
	uint64_t host_base;
	/* Whether the device has the memory mapped, and what it may do with
	 * it (a CUmemAccess_flags). */
	int device_mapped;
	unsigned access;
} cuda_pointer_info;

CUresult cuda_registry_sync_memops(CUdeviceptr address, int enabled);

/* The allocation that holds an address of the calling process or of a
 * device, or 0 when none does.  A device address is looked up first, then a
 * host address.  Time: O(allocations); Space: O(1). */
int cuda_registry_describe(uint64_t address, cuda_pointer_info *info);

#endif
