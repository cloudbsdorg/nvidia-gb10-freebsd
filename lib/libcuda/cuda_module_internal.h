/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the modules share: the module handle and the function
 * handle, the lock that guards them and the helpers that find them.  The
 * concerns are one file each: cuda_module.c (the registry and the module
 * API), cuda_module_image.c (the image and the JIT options),
 * cuda_module_build.c (the compile, the globals and the tables),
 * cuda_module_params.c (the parameters of a launch) and
 * cuda_module_launch.c (the configuration of a launch and the launch).
 */
#ifndef CUDA_NATIVE_CUDA_MODULE_INTERNAL_H_
#define CUDA_NATIVE_CUDA_MODULE_INTERNAL_H_

#include <pthread.h>
#include <stddef.h>

#include "cuda_internal.h"

struct CUmod_st;
struct CUfunc_st;

/* Read one file from offset zero. The caller owns the descriptor.
 * The allocator must return storage compatible with free(). */
CUresult cuda_module_load_fd(CUmodule *module, int fd,
    void *(*allocate)(size_t));

/* The magic of a module handle and of a function handle.  A handle whose
 * magic does not match is not a handle of this library. */
#define CUDA_MODULE_MAGIC 0x4d4f4431U
#define CUDA_FUNCTION_MAGIC 0x46554e31U

/* The module owns the argument storage until unload or a modern launch. */
typedef struct cuda_legacy_state {
	unsigned x, y, z, shared;
	size_t size;
	unsigned char *params;
} cuda_legacy_state;

bool cuda_legacy_shared_fits(CUfunction f, unsigned bytes);
CUresult cuda_legacy_copy(CUfunction handle, int offset, void *src,
    unsigned bytes, void *(*allocate)(size_t, size_t));

/* One kernel of a module: the handle the caller holds. */
struct CUfunc_st {
	unsigned magic;
	struct CUmod_st *module;
	const cuda_ptx_entry *entry;
	const cuda_code_entry *code;
	/* What cuFuncSetAttribute set: the dynamic shared memory the kernel
	 * may ask for (0 when unset) and the carveout it prefers. */
	int max_dynamic_shared;
	int carveout;
	cuda_legacy_state legacy;
};

/* One loaded module: the PTX that was scanned, the code the compiler made
 * of it, the handles of its kernels and the device addresses of its
 * globals. */
struct CUmod_st {
	unsigned magic;
	struct CUctx_st *context;
	cuda_ptx_info info;
	cuda_code code;
	int have_code;
	void *backend;
	unsigned busy;		/* launches in flight */
	struct CUfunc_st *functions;
	CUdeviceptr *globals;	/* one device address per module global */
	CUdeviceptr region;	/* the module data region of the compiler's
				 * answer, 0 if none; the globals of the answer
				 * are inside it */
	size_t region_bytes;
	struct CUmod_st *next;
};

/* The lock of the modules.  The condition is signalled, under the lock,
 * when a launch ends: an unload waits for the launches of its module. */
extern pthread_mutex_t cuda_module_lock;
extern pthread_cond_t cuda_module_idle;

/* Device architecture as a numeric module target. */
CUresult cuda_module_device_version(const struct CUctx_st *context, int *version);

/* The launch backend of the context, or null when the provider has none. */
const cuda_launch_ops *cuda_module_launch(const struct CUctx_st *context);
/* A failure and the reason of it. */
CUresult cuda_module_refuse(CUresult result, const char *reason);
/* The function of a handle; the module lock is held. */
struct CUfunc_st *cuda_module_function_find_locked(CUfunction handle);

/* What the JIT options ask of the log buffers (cuda_module_image.c). */
typedef struct cuda_jit_logs {
	char *error;
	size_t error_size;
	char *info;
	size_t info_size;
} cuda_jit_logs;

/* The log buffers of the JIT options of a load (cuda_module_image.c). */
CUresult cuda_module_jit_options(unsigned count, CUjit_option *options,
    void **values, cuda_jit_logs *logs);
/* Write a line to a log buffer of the JIT options. */
void cuda_module_log_write(char *buffer, size_t size, const char *text);
/* The length of the PTX text of an image, and the refusal of an image that
 * is not PTX text (cuda_module_image.c). */
CUresult cuda_module_image_check(const void *image, size_t *len);

/* What a module image holds, read: the PTX text, and the code the compiler
 * made of it when the image is a cuda-native cubin (cuda_module_cubin.c).
 * code_len is 0 for PTX text and for a cubin that holds the PTX alone. */
typedef struct cuda_module_source {
	const char *ptx;		/* NUL-terminated, ptx_len bytes */
	size_t ptx_len;
	const unsigned char *code;	/* the answer of the compiler, or null */
	size_t code_len;
	unsigned code_sm;		/* the architecture of the code */
	char *owned;			/* the copy of the PTX of a cubin */
} cuda_module_source;

/* Read the image of a module, PTX text or cuda-native cubin, and refuse
 * what is neither with the reason set.  The source is released with
 * cuda_module_source_free (cuda_module_cubin.c). */
CUresult cuda_module_source_read(const void *image, cuda_module_source *source);
void cuda_module_source_free(cuda_module_source *source);

/* Build a module: the code of the kernels, the device memory of the globals
 * and the handles of the functions (cuda_module_build.c). */
CUresult cuda_module_build(struct CUmod_st *module, const cuda_launch_ops *ops,
    const cuda_module_source *source, cuda_jit_logs *logs);

CUresult cuda_graph_check_launch(CUcontext context, const cuda_ptx_entry *entry,
    const CUDA_KERNEL_NODE_PARAMS *params);

/* The parameters of a launch, packed (cuda_module_params.c). */
CUresult cuda_module_pack_params(const cuda_ptx_entry *entry,
    void **kernel_params, void **extra, unsigned char **buffer);

#endif
