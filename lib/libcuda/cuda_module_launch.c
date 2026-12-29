/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The configuration of a launch and the launch itself.  The configuration
 * is checked against the limits of the CUDA driver API, of the device and
 * of the kernel; a launch that is refused names its reason.  The launch
 * runs without the module lock: a long kernel blocks no other module call,
 * and an unload of its module waits for it.
 */
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_kernel_internal.h"
#include "cuda_module_internal.h"
#include "cuda_registry_internal.h"
#include "cuda_sync_internal.h"

/* The configuration of a launch: the grid, the block and the dynamic
 * shared memory. */
typedef struct cuda_launch_config {
	unsigned grid[3];
	unsigned block[3];
	unsigned shared;
} cuda_launch_config;

/* The limits of the CUDA driver API on the axes of a launch.  They are the
 * same on every device this library exposes. */
#define GRID_X_MAX 0x7fffffffU
#define GRID_YZ_MAX 65535U
#define BLOCK_XY_MAX 1024U
#define BLOCK_Z_MAX 64U
/* A launch has a grid and a block of three axes each. */
#define GRID_AXES 3
#define LAUNCH_AXES (GRID_AXES + 3)

int
cuda_device_limit(const struct CUctx_st *context, CUdevice_attribute attribute,
    int fallback)
{
	int value = 0;

	if (context->device->provider->attribute(
	    context->device->physical_index, attribute, &value) !=
	    CUDA_SUCCESS || value <= 0)
		return (fallback);
	return (value);
}

static CUresult
config_axis(unsigned value, unsigned limit, const char *name)
{
	char text[96];

	if (value == 0) {
		snprintf(text, sizeof(text), "%s is zero", name);
		return (cuda_module_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	if (value > limit) {
		snprintf(text, sizeof(text), "%s is %u; the most is %u", name,
		    value, limit);
		return (cuda_module_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	return (CUDA_SUCCESS);
}

/* What the kernel itself says about its block: .reqntid is the exact shape,
 * .maxntid the most threads. */
static CUresult
config_kernel_block(const cuda_ptx_entry *entry, const cuda_launch_config *c,
    uint64_t threads)
{
	char text[128];

	if (entry->have_req && memcmp(entry->req_block, c->block,
	    sizeof(c->block)) != 0) {
		snprintf(text, sizeof(text), "the kernel's .reqntid is %u, %u, "
		    "%u: the block must be exactly that", entry->req_block[0],
		    entry->req_block[1], entry->req_block[2]);
		return (cuda_module_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	if (entry->max_threads != 0 && threads > entry->max_threads) {
		snprintf(text, sizeof(text), "the block has %llu threads; the "
		    "kernel's .maxntid allows %u", (unsigned long long)threads,
		    entry->max_threads);
		return (cuda_module_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	return (CUDA_SUCCESS);
}

/* The grid and the block: no zero, nothing over a limit of the axis, of the
 * device or of the kernel. */
static CUresult
config_dimensions(const struct CUctx_st *context, const cuda_ptx_entry *entry,
    const cuda_launch_config *c)
{
	static const struct {
		const char *name;
		unsigned limit;
	} axes[LAUNCH_AXES] = {
		{ "gridDimX", GRID_X_MAX }, { "gridDimY", GRID_YZ_MAX },
		{ "gridDimZ", GRID_YZ_MAX }, { "blockDimX", BLOCK_XY_MAX },
		{ "blockDimY", BLOCK_XY_MAX }, { "blockDimZ", BLOCK_Z_MAX }
	};
	uint64_t threads, device;
	CUresult result;
	unsigned i;

	for (i = 0; i < LAUNCH_AXES; i++) {
		result = config_axis(i < GRID_AXES ? c->grid[i] :
		    c->block[i - GRID_AXES],
		    axes[i].limit, axes[i].name);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	threads = (uint64_t)c->block[0] * c->block[1] * c->block[2];
	device = (uint64_t)cuda_device_limit(context,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, CUDA_DEFAULT_MAX_THREADS);
	if (threads > device)
		return (cuda_module_refuse(CUDA_ERROR_INVALID_VALUE,
		    "the block has more threads than the device allows a "
		    "block"));
	return (config_kernel_block(entry, c, threads));
}

static CUresult
config_check(const struct CUctx_st *context, const cuda_ptx_entry *entry,
    const cuda_launch_config *c)
{
	uint64_t shared;
	char text[160];
	int limit;
	CUresult result = config_dimensions(context, entry, c);

	if (result != CUDA_SUCCESS)
		return (result);
	shared = (uint64_t)entry->static_shared + c->shared;
	limit = cuda_device_limit(context,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
	    CUDA_DEFAULT_MAX_SHARED);
	if (shared > (uint64_t)limit) {
		snprintf(text, sizeof(text), "the block needs %llu bytes of "
		    "shared memory (static %u, dynamic %u); the device allows "
		    "%d", (unsigned long long)shared, entry->static_shared,
		    c->shared, limit);
		return (cuda_module_refuse(CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES,
		    text));
	}
	return (CUDA_SUCCESS);
}

CUresult
cuda_graph_check_launch(CUcontext context, const cuda_ptx_entry *entry,
    const CUDA_KERNEL_NODE_PARAMS *params)
{
	cuda_launch_config cfg = {
		{ params->gridDimX, params->gridDimY, params->gridDimZ },
		{ params->blockDimX, params->blockDimY, params->blockDimZ },
		params->sharedMemBytes
	};

	return (config_check(context, entry, &cfg));
}

/* A launch that is checked, packed and counted as in flight: what the
 * provider needs to run it once the module lock is let go. */
typedef struct launch_job {
	struct CUmod_st *module;
	const cuda_launch_ops *ops;
	void *provider_context;
	void *backend;
	cuda_launch_request request;
	unsigned char *packed;
} launch_job;

/* Check the launch and pack it; the module lock is held.  On success the
 * module counts the launch as in flight, so that an unload waits for it. */
static CUresult
launch_prepare(struct CUctx_st *context, struct CUfunc_st *func,
    const cuda_launch_config *cfg, void **kernel_params, void **extra,
    launch_job *job)
{
	const cuda_launch_ops *ops = cuda_module_launch(context);
	CUresult result;

	if (func->module->context != context)
		return (cuda_module_refuse(CUDA_ERROR_INVALID_CONTEXT,
		    "the function belongs to another context"));
	result = config_check(context, func->entry, cfg);
	if (result != CUDA_SUCCESS)
		return (result);
	if (ops == NULL)
		return (cuda_module_refuse(CUDA_ERROR_NOT_SUPPORTED,
		    "this provider cannot run kernels"));
	result = cuda_module_pack_params(func->entry, kernel_params, extra,
	    &job->packed);
	if (result != CUDA_SUCCESS)
		return (result);
	memset(&job->request, 0, sizeof(job->request));
	job->request.entry = func->entry;
	job->request.code = func->code;
	memcpy(job->request.grid, cfg->grid, sizeof(job->request.grid));
	memcpy(job->request.block, cfg->block, sizeof(job->request.block));
	job->request.shared_bytes = cfg->shared;
	job->request.params = job->packed;
	job->request.param_bytes = func->entry->param_bytes;
	job->request.module_data = func->module->region;
	job->module = func->module;
	job->ops = ops;
	job->provider_context = context->provider_context;
	job->backend = func->module->backend;
	if (context->profiling && context->profile_launches != ULLONG_MAX)
		context->profile_launches++;
	job->module->busy++;
	return (CUDA_SUCCESS);
}

/* The launch runs without the module lock: a long kernel blocks no other
 * module call, and an unload of its module waits for it. */
static CUresult
launch_run(launch_job *job)
{
	CUresult result;

	result = job->ops->launch(job->provider_context, job->backend,
	    &job->request);
	free(job->packed);
	pthread_mutex_lock(&cuda_module_lock);
	job->module->busy--;
	pthread_cond_broadcast(&cuda_module_idle);
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

/* #lizard forgives -- the eleven parameters are the signature of cuLaunchKernel in the CUDA driver API; they are folded into a launch_config at once */
CUresult
cuLaunchKernel(CUfunction f, unsigned int gridDimX, unsigned int gridDimY,
    unsigned int gridDimZ, unsigned int blockDimX, unsigned int blockDimY,
    unsigned int blockDimZ, unsigned int sharedMemBytes, CUstream hStream,
    void **kernelParams, void **extra)
{
	cuda_launch_config cfg = {
		{ gridDimX, gridDimY, gridDimZ },
		{ blockDimX, blockDimY, blockDimZ }, sharedMemBytes
	};
	struct CUctx_st *context;
	struct CUfunc_st *func;
	struct CUstream_st *held = NULL;
	launch_job job;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (f == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	/* A launch runs when it is submitted, so the work queued on its
	 * stream before it (a wait for an event, a record) is reached first;
	 * the null stream is the default stream. */
	result = cuda_stream_run_begin(hStream, context, &held);
	if (result != CUDA_SUCCESS)
		return (result);
	memset(&job, 0, sizeof(job));
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(f);
	if (func == NULL)
		result = cuda_module_refuse(CUDA_ERROR_INVALID_HANDLE, "the "
		    "function belongs to no loaded module");
	else
		result = launch_prepare(context, func, &cfg, kernelParams,
		    extra, &job);
	if (result == CUDA_SUCCESS) {
		free(func->legacy.params);
		func->legacy = (cuda_legacy_state){ 0 };
	}
	pthread_mutex_unlock(&cuda_module_lock);
	if (result == CUDA_SUCCESS)
		result = launch_run(&job);
	cuda_stream_release(held);
	return (result);
}

/* Collection and submission share the module lock. Count each accepted
 * kernel at dispatch, independently of the provider's eventual result. */
static void
profile_unlock(void)
{
	pthread_mutex_unlock(&cuda_registry_lock);
	pthread_mutex_unlock(&cuda_module_lock);
}

/* Take locks in module -> registry order. Keep the binding live until
 * the caller finishes accessing the counter or collection flag. */
static CUresult
profile_lock(CUcontext *ctx)
{
	cuda_device *device;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_module_lock);
	pthread_mutex_lock(&cuda_registry_lock);
	*ctx = cuda_current_context_locked();
	device = cuda_context_lookup_locked(*ctx);
	if (device == NULL || (*ctx == &device->primary_state && device->closing)) {
		profile_unlock();
		return (CUDA_ERROR_INVALID_CONTEXT);
	}
	return (CUDA_SUCCESS);
}

static CUresult
profile_set_enabled(bool enabled)
{
	CUcontext ctx;
	CUresult result = profile_lock(&ctx);

	if (result != CUDA_SUCCESS)
		return (result);
	ctx->profiling = enabled;
	profile_unlock();
	return (CUDA_SUCCESS);
}

CUresult
cuProfilerStart(void)
{
	return (profile_set_enabled(true));
}

CUresult
cuProfilerStop(void)
{
	return (profile_set_enabled(false));
}

CUresult
cudaNativeProfileLaunchCount(unsigned long long *count)
{
	CUcontext ctx;
	CUresult result;

	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = profile_lock(&ctx);
	if (result != CUDA_SUCCESS)
		return (result);
	*count = ctx->profile_launches;
	profile_unlock();
	return (CUDA_SUCCESS);
}


/* The lock protects the legacy settings until launch_prepare copies the
 * parameter buffer. The provider then runs without the lock. */
static CUresult
legacy_prepare(CUcontext ctx, CUfunction f, unsigned width, unsigned height,
    launch_job *job)
{
	cuda_legacy_state *state = &f->legacy;
	cuda_launch_config cfg = {
		{ width, height, 1 }, { state->x, state->y, state->z },
		state->shared
	};
	/* The declared total may include padding that was never allocated. */
	size_t packed = state->size < f->entry->param_bytes ?
	    state->size : f->entry->param_bytes;
	void *extra[] = {
		CU_LAUNCH_PARAM_BUFFER_POINTER, state->params,
		CU_LAUNCH_PARAM_BUFFER_SIZE, &packed,
		CU_LAUNCH_PARAM_END
	};

	if (f->module->context != ctx)
		return (CUDA_ERROR_INVALID_CONTEXT);
	/* A size declaration cannot substitute for the kernel arguments. */
	if (packed != 0 && state->params == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (!cuda_legacy_shared_fits(f, state->shared))
		return (CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	return (launch_prepare(ctx, f, &cfg, NULL, extra, job));
}

CUresult
cuLaunchGrid(CUfunction handle, int width, int height)
{
	CUcontext context;
	CUfunction f;
	struct CUstream_st *held = NULL;
	launch_job job = { 0 };
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (width <= 0 || height <= 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_stream_run_begin(NULL, context, &held);
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_module_lock);
	f = cuda_module_function_find_locked(handle);
	if (f == NULL)
		result = CUDA_ERROR_INVALID_HANDLE;
	else
		result = legacy_prepare(context, f, width, height, &job);
	pthread_mutex_unlock(&cuda_module_lock);
	if (result == CUDA_SUCCESS)
		result = launch_run(&job);
	cuda_stream_release(held);
	return (result);
}

CUresult
cuLaunch(CUfunction handle)
{
	return (cuLaunchGrid(handle, 1, 1));
}
