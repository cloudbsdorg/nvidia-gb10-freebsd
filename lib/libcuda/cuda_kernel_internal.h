/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_kernel_internal.h - what the calls about a kernel share: what a kernel
 * says about itself, what a multiprocessor of its device holds, and the
 * occupancy that follows from the two.  The concerns are one file each:
 * cuda_func_attr.c (the attributes), cuda_occupancy.c (the occupancy) and
 * cuda_launch_ex.c (the launch with attributes).
 */
#ifndef CUDA_NATIVE_CUDA_KERNEL_INTERNAL_H_
#define CUDA_NATIVE_CUDA_KERNEL_INTERNAL_H_

#include <stddef.h>

#include "cuda_internal.h"

/* The threads of a warp: every device this library exposes. */
#define CUDA_WARP_SIZE		32U
/* What the device attributes of a block fall back to when the provider
 * names none: the threads and the shared memory a block may have. */
#define CUDA_DEFAULT_MAX_THREADS	1024
#define CUDA_DEFAULT_MAX_SHARED	(48 * 1024)

/* An attribute of the device of a context, or the fallback when the
 * provider does not report it or reports none (cuda_module_launch.c). */
int cuda_device_limit(const struct CUctx_st *context,
    CUdevice_attribute attribute, int fallback);

/* What a kernel says about itself, copied out of its module under the lock. */
typedef struct cuda_function_info {
	struct CUctx_st *context;
	unsigned static_shared;		/* the larger of the PTX and the code */
	unsigned max_threads;		/* .maxntid, 0 when none */
	unsigned req_threads;		/* the product of .reqntid, 0 when none */
	unsigned ptx_version;		/* major * 10 + minor */
	int have_code;			/* the compiler made code of it */
	unsigned gprs;			/* registers of a thread, with code */
	unsigned local_bytes;
	int max_dynamic_shared;		/* cuFuncSetAttribute, 0 when unset */
	int carveout;			/* cuFuncSetAttribute, or the default */
} cuda_function_info;

/* What a multiprocessor of a device holds. */
typedef struct cuda_sm_limits {
	unsigned threads;		/* resident threads */
	unsigned blocks;		/* resident blocks */
	unsigned registers;		/* of the multiprocessor */
	unsigned block_registers;	/* the most a block may take */
	unsigned shared;		/* bytes of the multiprocessor */
	unsigned block_shared;		/* the most a block may take, opted in */
	unsigned shared_unit;		/* shared memory is given in this unit */
	unsigned shared_reserved;	/* bytes the system takes of each block */
} cuda_sm_limits;

/* The kernel a call names, in the current context: the library is
 * initialized, the handle is a loaded kernel of the context
 * (cuda_module.c). */
CUresult cuda_function_info_get(CUfunction function,
    cuda_function_info *info);
/* Keep one attribute cuFuncSetAttribute sets, and leave the other as it is;
 * the kernel is still there or not (cuda_module.c). */
CUresult cuda_function_set_dynamic_shared(CUfunction function, int value);
CUresult cuda_function_set_carveout(CUfunction function, int value);
/* The limits of a multiprocessor of the device of a context, or why they
 * are not known (cuda_occupancy.c). */
CUresult cuda_sm_limits_get(const struct CUctx_st *context,
    cuda_sm_limits *limits);
/* The most threads a block of the kernel may have: the device, the kernel
 * and the registers it needs (cuda_func_attr.c). */
unsigned cuda_function_max_threads(const struct CUctx_st *context,
    const cuda_function_info *info, const cuda_sm_limits *limits);
/* The registers a warp of threads that use gprs registers takes: the one
 * rule of the maximum threads of a block and of the occupancy. */
unsigned cuda_register_warp(unsigned gprs);
/* The active blocks of one multiprocessor (cuda_occupancy.c). */
unsigned cuda_occupancy_blocks(const cuda_sm_limits *limits,
    const cuda_function_info *info, unsigned block_size, size_t dynamic);

#endif
