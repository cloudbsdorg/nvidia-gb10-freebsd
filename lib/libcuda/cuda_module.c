/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Modules and kernel launches.  The shared code owns the CUDA contract here:
 * what a module image may be, which names a module answers, how the
 * parameters of a kernel are packed, which launch configurations are
 * refused and with which result.  The provider owns the running: the fake
 * provider records a launch, the nvrm provider hands it to libnvrm.
 *
 * Only PTX text is a module image.  It is scanned (cuda_ptx.c) for the
 * kernels, their parameter layout and the module globals, and, for a
 * provider that runs compiled code, compiled by the helper program of
 * cuda_compiler.c.  A launch is synchronous: it returns when the provider
 * has run it.
 *
 * This file holds the registry of the modules and the module API of the
 * driver: the load, the unload and the lookups of a kernel and of a
 * global.  The concerns beside it live in their own files:
 * cuda_module_image.c (the image and the JIT options),
 * cuda_module_build.c (the compile, the globals and the tables),
 * cuda_module_params.c (the parameters of a launch) and
 * cuda_module_launch.c (the configuration of a launch and the launch).
 */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_kernel_internal.h"
#include "cuda_module_internal.h"

pthread_mutex_t cuda_module_lock = PTHREAD_MUTEX_INITIALIZER;
/* Signalled when a launch ends: an unload waits for the launches of its
 * module. */
pthread_cond_t cuda_module_idle = PTHREAD_COND_INITIALIZER;
static struct CUmod_st *modules;

CUresult
cuda_module_refuse(CUresult result, const char *reason)
{
	cuda_reason_set(reason);
	return (result);
}

#ifdef CUDA_NATIVE_TESTING
/* A test makes the provider look as if it had no launch backend, or gives it
 * one of its own. */
static int test_no_launch;
static const cuda_launch_ops *test_ops;

void
cuda_module_test_no_launch(int on)
{
	test_no_launch = on;
}

void
cuda_module_test_ops(const cuda_launch_ops *ops)
{
	test_ops = ops;
}
#endif

const cuda_launch_ops *
cuda_module_launch(const struct CUctx_st *context)
{
#ifdef CUDA_NATIVE_TESTING
	if (test_no_launch)
		return (NULL);
	if (test_ops != NULL)
		return (test_ops);
#endif
	if (context == NULL || context->device == NULL)
		return (NULL);
	return (context->device->provider->launch);
}

/* A module handle is valid when it is in the list; the list is the only
 * truth, so a handle of a module that is gone is refused and never read. */
static struct CUmod_st *
cuda_module_find_locked(CUmodule handle)
{
	struct CUmod_st *m;

	for (m = modules; m != NULL; m = m->next)
		if (m == handle && m->magic == CUDA_MODULE_MAGIC)
			return (m);
	return (NULL);
}

struct CUfunc_st *
cuda_module_function_find_locked(CUfunction handle)
{
	struct CUmod_st *m;
	unsigned i;

	for (m = modules; m != NULL; m = m->next)
		for (i = 0; i < m->info.nentries; i++)
			if (&m->functions[i] == handle &&
			    handle->magic == CUDA_FUNCTION_MAGIC)
				return (handle);
	return (NULL);
}

/* Enter a call that names a module: the library must be initialized, the
 * handle must be a loaded module.  On success the module lock is held. */
static CUresult
cuda_module_enter(CUmodule hmod, struct CUmod_st **m)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (hmod == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	pthread_mutex_lock(&cuda_module_lock);
	*m = cuda_module_find_locked(hmod);
	if (*m == NULL) {
		pthread_mutex_unlock(&cuda_module_lock);
		cuda_reason_set("the module is not loaded");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	return (CUDA_SUCCESS);
}

static void
cuda_module_destroy(struct CUmod_st *m, int free_globals)
{
	const cuda_launch_ops *ops = cuda_module_launch(m->context);
	unsigned i;

	if (m->backend != NULL && ops != NULL)
		(void)ops->module_unload(m->backend);
	for (i = 0; free_globals && m->globals != NULL &&
	    i < m->info.nglobals; i++) {
		cuda_allocation *a;

		if (m->globals[i] == 0 || (m->region != 0 &&
		    m->globals[i] >= m->region &&
		    m->globals[i] - m->region < m->region_bytes))
			continue;	/* inside the region: freed with it */
		a = cuda_registry_take(m->globals[i]);
		if (a != NULL)
			cuda_registry_free_allocation(a);
	}
	if (free_globals && m->region != 0) {
		cuda_allocation *r = cuda_registry_take(m->region);

		if (r != NULL)
			cuda_registry_free_allocation(r);
	}
	m->magic = 0;
	free(m->globals);
	for (i = 0; m->functions != NULL && i < m->info.nentries; i++)
		free(m->functions[i].legacy.params);
	free(m->functions);
	cuda_code_free(&m->code);
	cuda_ptx_free(&m->info);
	free(m);
}

void
cuda_module_drop_context(struct CUctx_st *context)
{
	struct CUmod_st **link, *m;

	pthread_mutex_lock(&cuda_module_lock);
	for (;;) {
		/* Each round starts from the head: the lock is let go while a
		 * module waits for its launches, and the list may change. */
		for (link = &modules; *link != NULL; link = &(*link)->next)
			if ((*link)->context == context)
				break;
		m = *link;
		if (m == NULL)
			break;
		*link = m->next;
		while (m->busy > 0)
			pthread_cond_wait(&cuda_module_idle, &cuda_module_lock);
		/* The registry frees the globals with the context. */
		cuda_module_destroy(m, 0);
	}
	context->profiling = false;
	context->profile_launches = 0;
	pthread_mutex_unlock(&cuda_module_lock);
}

static CUresult
module_load(CUmodule *module, const void *image, unsigned count,
    CUjit_option *options, void **values)
{
	struct CUctx_st *context;
	const cuda_launch_ops *ops;
	struct CUmod_st *m;
	cuda_jit_logs logs;
	CUresult result;
	cuda_module_source source;

	if (module == NULL || image == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	result = cuda_module_jit_options(count, options, values, &logs);
	if (result != CUDA_SUCCESS)
		return (result);
	*module = NULL;
	ops = cuda_module_launch(context);
	if (ops == NULL) {
		cuda_reason_set("this provider cannot run kernels");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	result = cuda_module_source_read(image, &source);
	if (result != CUDA_SUCCESS)
		return (result);
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		cuda_module_source_free(&source);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	m->context = context;
	result = cuda_module_build(m, ops, &source, &logs);
	cuda_module_source_free(&source);
	if (result != CUDA_SUCCESS) {
		/* The provider keeps nothing of a module that failed to
		 * load: its handle is still null here. */
		cuda_module_destroy(m, 1);
		return (result);
	}
	m->magic = CUDA_MODULE_MAGIC;
	pthread_mutex_lock(&cuda_module_lock);
	m->next = modules;
	modules = m;
	pthread_mutex_unlock(&cuda_module_lock);
	cuda_module_log_write(logs.info, logs.info_size, "");
	*module = m;
	return (CUDA_SUCCESS);
}

CUresult
cuModuleLoadData(CUmodule *module, const void *image)
{
	return (module_load(module, image, 0, NULL, NULL));
}

CUresult
cuModuleLoadDataEx(CUmodule *module, const void *image,
    unsigned int numOptions, CUjit_option *options, void **optionValues)
{
	return (module_load(module, image, numOptions, options,
	    optionValues));
}

CUresult
cuModuleUnload(CUmodule hmod)
{
	struct CUmod_st **link, *m = NULL;
	CUresult result;

	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (hmod == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	pthread_mutex_lock(&cuda_module_lock);
	for (link = &modules; *link != NULL; link = &(*link)->next)
		if (*link == hmod) {
			m = *link;
			*link = m->next;
			break;
		}
	if (m == NULL) {
		pthread_mutex_unlock(&cuda_module_lock);
		cuda_reason_set("the module is not loaded");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	while (m->busy > 0)
		pthread_cond_wait(&cuda_module_idle, &cuda_module_lock);
	cuda_module_destroy(m, 1);
	pthread_mutex_unlock(&cuda_module_lock);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleGetLoadingMode(CUmoduleLoadingMode *mode)
{
	CUresult result;

	if (mode == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	/* The module builder creates all functions before publishing a handle. */
	if (result == CUDA_SUCCESS)
		*mode = CU_MODULE_EAGER_LOADING;
	return (result);
}

CUresult
cuModuleGetFunctionCount(unsigned int *count, CUmodule mod)
{
	struct CUmod_st *m;
	CUresult result;

	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_module_enter(mod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	*count = m->info.nentries;
	pthread_mutex_unlock(&cuda_module_lock);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleEnumerateFunctions(CUfunction *functions, unsigned int capacity,
    CUmodule mod)
{
	CUmodule m;
	CUresult result;

	if (functions == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_module_enter(mod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_current_context() != m->context)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else
		for (unsigned i = 0; i < capacity && i < m->info.nentries; i++)
			functions[i] = &m->functions[i];
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuFuncGetModule(CUmodule *module, CUfunction function)
{
	struct CUfunc_st *func;
	CUresult result;

	if (module == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(function);
	if (func == NULL)
		result = CUDA_ERROR_INVALID_HANDLE;
	else
		*module = func->module;
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuModuleGetFunction(CUfunction *hfunc, CUmodule hmod, const char *name)
{
	struct CUmod_st *m;
	CUresult result;
	unsigned i;

	if (hfunc == NULL || name == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_module_enter(hmod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	result = CUDA_ERROR_NOT_FOUND;
	for (i = 0; i < m->info.nentries; i++)
		if (strcmp(m->info.entries[i].name, name) == 0) {
			*hfunc = &m->functions[i];
			result = CUDA_SUCCESS;
			break;
		}
	pthread_mutex_unlock(&cuda_module_lock);
	if (result != CUDA_SUCCESS)
		cuda_reason_set("the module has no kernel of this name");
	return (result);
}

CUresult
cuModuleGetGlobal(CUdeviceptr *dptr, size_t *bytes, CUmodule hmod,
    const char *name)
{
	struct CUmod_st *m;
	CUresult result;
	unsigned i;

	if (name == NULL || (dptr == NULL && bytes == NULL))
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_module_enter(hmod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	result = CUDA_ERROR_NOT_FOUND;
	for (i = 0; i < m->info.nglobals; i++)
		if (strcmp(m->info.globals[i].name, name) == 0) {
			if (m->have_code && m->info.globals[i].is_const) {
				pthread_mutex_unlock(&cuda_module_lock);
				cuda_reason_set("a .const global is constant "
				    "data of the kernels: it has no address "
				    "that cuModuleGetGlobal can give yet");
				return (CUDA_ERROR_NOT_SUPPORTED);
			}
			if (dptr != NULL)
				*dptr = m->globals[i];
			if (bytes != NULL)
				*bytes = m->info.globals[i].size;
			result = CUDA_SUCCESS;
			break;
		}
	pthread_mutex_unlock(&cuda_module_lock);
	if (result != CUDA_SUCCESS)
		cuda_reason_set("the module has no global of this name");
	return (result);
}

/* ---- what a kernel says about itself ---------------------------------------- */

/* The product of the three numbers of a block shape. */
static unsigned
shape_threads(const unsigned shape[3])
{
	return (shape[0] * shape[1] * shape[2]);
}

CUresult
cuda_function_info_get(CUfunction function, cuda_function_info *info)
{
	const struct CUfunc_st *func;
	struct CUctx_st *context;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (function == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(function);
	if (func == NULL)
		result = cuda_module_refuse(CUDA_ERROR_INVALID_HANDLE, "the "
		    "function belongs to no loaded module");
	else if (func->module->context != context)
		result = cuda_module_refuse(CUDA_ERROR_INVALID_CONTEXT, "the "
		    "function belongs to another context");
	else {
		memset(info, 0, sizeof(*info));
		info->context = context;
		info->static_shared = func->entry->static_shared;
		info->max_threads = func->entry->max_threads;
		info->req_threads = func->entry->have_req ?
		    shape_threads(func->entry->req_block) : 0;
		info->ptx_version = func->module->info.ptx_version;
		info->max_dynamic_shared = func->max_dynamic_shared;
		info->carveout = func->carveout;
		if (func->code != NULL) {
			info->have_code = 1;
			info->gprs = func->code->gprs;
			info->local_bytes = func->code->local_bytes;
			if (func->code->shared_bytes > info->static_shared)
				info->static_shared = func->code->shared_bytes;
		}
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

/* Set one field of a kernel under the module lock. */
static CUresult
function_set(CUfunction function, int *(*field)(struct CUfunc_st *), int value)
{
	struct CUfunc_st *func;
	CUresult result = CUDA_SUCCESS;

	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(function);
	if (func == NULL)
		result = cuda_module_refuse(CUDA_ERROR_INVALID_HANDLE, "the "
		    "function belongs to no loaded module");
	else
		*field(func) = value;
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

static int *
dynamic_field(struct CUfunc_st *func)
{
	return (&func->max_dynamic_shared);
}

static int *
carveout_field(struct CUfunc_st *func)
{
	return (&func->carveout);
}

CUresult
cuda_function_set_dynamic_shared(CUfunction function, int value)
{
	return (function_set(function, dynamic_field, value));
}

CUresult
cuda_function_set_carveout(CUfunction function, int value)
{
	return (function_set(function, carveout_field, value));
}
