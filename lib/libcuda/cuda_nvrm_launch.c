/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the launch backend: kernels run through the compute
 * interface of libnvrm (cuda_nvrm_compute.h).
 */
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_compute.h"
#include "cuda_nvrm_internal.h"

/* The calls of the compute interface, filled once under the lock. */
static pthread_mutex_t compute_lock = PTHREAD_MUTEX_INITIALIZER;
static cuda_nvrm_compute_api compute_api;
static int compute_api_ready;

/*
 * Kernels run through the compute interface of libnvrm (cuda_nvrm_compute.h).
 * It is a stub in this sense: libnvrm has no such calls yet, so on a real
 * system a launch answers CUDA_ERROR_NOT_SUPPORTED with the reason, and the
 * tests drive the whole path through a bound, scripted copy of the calls.
 */
void
cudaNvrmBindComputeApi(const cuda_nvrm_compute_api *api)
{
	if (api == NULL)
		return;
	pthread_mutex_lock(&compute_lock);
	compute_api = *api;
	compute_api_ready = 1;
	pthread_mutex_unlock(&compute_lock);
}

static int
compute_bind_symbols(void *handle)
{
	int failed = 0;

#define	CBIND(field, type, name) do {					\
	compute_api.field = (type)dlsym(handle, name);			\
	if (compute_api.field == NULL)					\
		failed = 1;						\
} while (0)
	CBIND(open, int (*)(nvrm_client *, const nvrm_device *,
	    nvrm_compute **), "nvrm_compute_open");
	CBIND(close, int (*)(nvrm_compute *), "nvrm_compute_close");
	CBIND(kernel_create, int (*)(nvrm_compute *,
	    const nvrm_compute_kernel_params *, nvrm_compute_kernel **),
	    "nvrm_compute_kernel_create");
	CBIND(kernel_destroy, int (*)(nvrm_compute_kernel *),
	    "nvrm_compute_kernel_destroy");
	CBIND(launch, int (*)(nvrm_compute *, nvrm_compute_kernel *,
	    const nvrm_compute_launch_params *), "nvrm_compute_launch");
	CBIND(wait, int (*)(nvrm_compute *, uint64_t), "nvrm_compute_wait");
	CBIND(errmsg, const char *(*)(const nvrm_compute *),
	    "nvrm_compute_errmsg");
#undef	CBIND
	return (failed);
}

static void
compute_clear(void)
{
	memset(&compute_api, 0, sizeof(compute_api));
}

/* Load the compute calls of libnvrm once; 0 when they are bound. */
static int
compute_load(void)
{
	int rc;

	pthread_mutex_lock(&compute_lock);
	rc = cuda_nvrm_load_interface(&compute_api_ready, compute_bind_symbols,
	    compute_clear, "libnvrm has no compute launch interface yet "
	    "(nvrm_compute_*): kernels cannot run on this system");
	pthread_mutex_unlock(&compute_lock);
	return (rc);
}

/* Whether kernels can run at all: the compute calls must be there. */
static CUresult
nvrm_launch_ready(void)
{
	return (compute_load() == 0 ? CUDA_SUCCESS : CUDA_ERROR_NOT_SUPPORTED);
}

/* A failure of a compute call, as a CUDA result. */
static CUresult
compute_result(int rc, const nvrm_compute *queue)
{
	const char *message = NULL;

	if (rc == NVRM_OK)
		return (CUDA_SUCCESS);
	if (queue != NULL && compute_api.errmsg != NULL)
		message = compute_api.errmsg(queue);
	if (message == NULL || *message == '\0')
		message = "libnvrm refused the compute call";
	cuda_reason_set(message);
	switch (rc) {
	case NVRM_E_NOMEM:
	case NVRM_E_NOSLOT:
		return (CUDA_ERROR_OUT_OF_MEMORY);
	case NVRM_E_INVAL:
	case NVRM_E_RANGE:
	case NVRM_E_DENIED:
		return (CUDA_ERROR_INVALID_VALUE);
	case NVRM_E_NOTSUP:
		return (CUDA_ERROR_NOT_SUPPORTED);
	case NVRM_E_TIMEOUT:
		return (CUDA_ERROR_LAUNCH_TIMEOUT);
	default:
		return (CUDA_ERROR_LAUNCH_FAILED);
	}
}

/*
 * A failure while a queue or a kernel is being made is a refusal of resources
 * by the RM (an address range, a mapping), never a failed launch.  CUDA
 * documents CUDA_ERROR_OUT_OF_MEMORY for "unable to allocate enough memory or
 * other resources to perform the requested operation" and
 * CUDA_ERROR_OPERATING_SYSTEM for a failed call of the operating system;
 * CUDA_ERROR_LAUNCH_FAILED is for a kernel that failed while it ran.  The
 * reason is the sentence of libnvrm (the queue's, or the client's when no
 * queue was made), with the RM status in it.
 */
static CUresult
compute_setup_result(int rc, const nvrm_compute *queue,
    const nvrm_client *client)
{
	const char *message = NULL;

	if (rc != NVRM_E_RM && rc != NVRM_E_IO)
		return (compute_result(rc, queue));
	if (queue != NULL && compute_api.errmsg != NULL)
		message = compute_api.errmsg(queue);
	if ((message == NULL || *message == '\0') && client != NULL &&
	    cuda_nvrm_calls.client_errmsg != NULL)
		message = cuda_nvrm_calls.client_errmsg(client);
	if (message == NULL || *message == '\0')
		message = "libnvrm refused the compute call";
	cuda_reason_set(message);
	return (rc == NVRM_E_IO ? CUDA_ERROR_OPERATING_SYSTEM :
	    CUDA_ERROR_OUT_OF_MEMORY);
}

/* Close the compute queue of a context that opened one.  The answer says
 * the work of the context may not have run; the queue is closed all the
 * same. */
CUresult
cuda_nvrm_compute_close(nvrm_context *model)
{
	if (model->compute == NULL || !compute_api_ready)
		return (CUDA_SUCCESS);
	return (compute_result(compute_api.close(model->compute), NULL));
}

/* Wait for the compute queue of a context: until every launch queued on it
 * is done.  A context that never opened a queue has nothing queued. */
CUresult
cuda_nvrm_compute_wait_idle(nvrm_context *model)
{
	nvrm_compute *queue;

	pthread_mutex_lock(&model->queue_lock);
	queue = model->compute;
	pthread_mutex_unlock(&model->queue_lock);
	if (queue == NULL || !compute_api_ready)
		return (CUDA_SUCCESS);
	return (compute_result(compute_api.wait(queue, UINT64_MAX), queue));
}

/* The kernels of one loaded module: one libnvrm kernel per entry of the
 * code, in the order of the code. */
typedef struct nvrm_module {
	nvrm_context *model;
	unsigned count;
	nvrm_compute_kernel **kernels;
	const cuda_ptx_entry *entries;
	int has_region;		/* the answer has a module data region: a launch
				 * must be given its address */
} nvrm_module;

/* Destroy the kernels made so far and free the module. */
static void
nvrm_module_discard(nvrm_module *created, unsigned made)
{
	unsigned i;

	for (i = 0; i < made; i++)
		(void)compute_api.kernel_destroy(created->kernels[i]);
	free(created->kernels);
	free(created);
}

/* The kernel of entry i of the module, made from the code of the compiler.
 * The static shared memory is what the compiler reports: its contract says
 * that figure holds the shared variables of the PTX. */
static CUresult
nvrm_kernel_make(nvrm_module *created, const cuda_module_image *image,
    unsigned i)
{
	const cuda_code_entry *code;
	nvrm_compute_kernel_params params;
	int rc;

	code = cuda_code_find(image->code, created->entries[i].name);
	if (code == NULL) {
		cuda_reason_set("the module has a kernel with no code");
		return (CUDA_ERROR_INVALID_IMAGE);
	}
	memset(&params, 0, sizeof(params));
	params.size = sizeof(params);
	params.name = created->entries[i].name;
	params.code = code->code;
	params.code_bytes = code->code_bytes;
	params.gprs = code->gprs;
	params.shared_bytes = code->shared_bytes;
	params.local_bytes = code->local_bytes;
	params.param_bytes = created->entries[i].param_bytes;
	/* the constant data of the module is constant buffer 1 of the kernel */
	params.const_data = code->const_data;
	params.const_bytes = code->const_bytes;
	rc = compute_api.kernel_create(created->model->compute, &params,
	    &created->kernels[i]);
	if (rc != NVRM_OK) {
		created->kernels[i] = NULL;
		return (compute_setup_result(rc, created->model->compute,
		    created->model->client));
	}
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_module_load(void *context, const cuda_module_image *image, void **module)
{
	nvrm_context *model = context;
	nvrm_module *created;
	CUresult result;
	unsigned i;
	int rc;

	if (model == NULL || image == NULL || module == NULL ||
	    image->info == NULL || image->code == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = nvrm_launch_ready();
	if (result != CUDA_SUCCESS)
		return (result);
	/* Two threads load into the same context: the queue is opened by
	 * the first, the second uses it. */
	pthread_mutex_lock(&model->queue_lock);
	if (model->compute == NULL) {
		rc = compute_api.open(model->client, model->device,
		    &model->compute);
		if (rc != NVRM_OK) {
			model->compute = NULL;
			pthread_mutex_unlock(&model->queue_lock);
			return (compute_setup_result(rc, NULL, model->client));
		}
	}
	pthread_mutex_unlock(&model->queue_lock);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->model = model;
	created->count = image->info->nentries;
	created->entries = image->info->entries;
	created->has_region = image->code->nvars != 0;
	created->kernels = calloc(created->count ? created->count : 1,
	    sizeof(*created->kernels));
	if (created->kernels == NULL) {
		free(created);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	for (i = 0; i < created->count; i++) {
		result = nvrm_kernel_make(created, image, i);
		if (result != CUDA_SUCCESS) {
			nvrm_module_discard(created, i);
			return (result);
		}
	}
	*module = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_module_unload(void *module)
{
	nvrm_module *loaded = module;
	CUresult result = CUDA_SUCCESS, one;
	unsigned i;

	if (loaded == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* Every kernel is gone whatever the answer; the first error of the
	 * waits is the answer (the GPU may still have read a code that is
	 * kept mapped until the queue closes). */
	for (i = 0; i < loaded->count; i++) {
		if (loaded->kernels[i] == NULL)
			continue;
		one = compute_result(compute_api.kernel_destroy(
		    loaded->kernels[i]), NULL);
		if (result == CUDA_SUCCESS)
			result = one;
	}
	free(loaded->kernels);
	free(loaded);
	return (result);
}

static CUresult
nvrm_launch(void *context, void *module, const cuda_launch_request *request)
{
	nvrm_context *model = context;
	nvrm_module *loaded = module;
	nvrm_compute_launch_params params;
	unsigned i;
	int rc;

	if (model == NULL || loaded == NULL || request == NULL ||
	    request->entry == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	for (i = 0; i < loaded->count; i++)
		if (&loaded->entries[i] == request->entry)
			break;
	if (i == loaded->count || loaded->kernels[i] == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	memset(&params, 0, sizeof(params));
	params.size = sizeof(params);
	memcpy(params.grid, request->grid, sizeof(params.grid));
	memcpy(params.block, request->block, sizeof(params.block));
	params.shared_bytes = request->shared_bytes;
	params.params = request->params;
	params.param_bytes = request->param_bytes;
	/* the code finds the .global objects of the module through this base */
	if (loaded->has_region && request->module_data == 0) {
		cuda_reason_set("the module has a data region and the launch "
		    "has no address for it");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	params.module_data_va = request->module_data;
	rc = compute_api.launch(model->compute, loaded->kernels[i],
	    &params);
	if (rc != NVRM_OK)
		return (compute_result(rc, model->compute));
	/* Synchronous: wait for the queue, no deadline of our own (0 would be
	 * the library's default deadline of two seconds, too short for a
	 * kernel); a dead channel answers NVRM_E_LOST. */
	rc = compute_api.wait(model->compute, UINT64_MAX);
	return (compute_result(rc, model->compute));
}

const cuda_launch_ops cuda_nvrm_launch_ops = {
	.ready = nvrm_launch_ready,
	.needs_code = 1,
	.module_load = nvrm_module_load,
	.module_unload = nvrm_module_unload,
	.launch = nvrm_launch
};
