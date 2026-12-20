/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Immutable packed launch arguments outlive the caller's parameter list.
 * Replacing a node publishes new storage, leaving snapshots unchanged.
 */
#include <stdatomic.h>
#include <stdlib.h>

#include "cuda_graph_internal.h"
#include "cuda_module_internal.h"

struct cuda_graph_kernel {
	atomic_uint refs;
	CUDA_KERNEL_NODE_PARAMS params;
	unsigned char *packed;
	size_t bytes;
	void *arguments[];
};

void
cuda_graph_retain_action(const struct cuda_graph_action *action)
{
	if (action->type == CU_GRAPH_NODE_TYPE_GRAPH)
		cuda_graph_child_retain(action->child);
	else if (action->type == CU_GRAPH_NODE_TYPE_KERNEL)
		atomic_fetch_add(&action->kernel->refs, 1);
}

void
cuda_graph_drop_action(const struct cuda_graph_action *action)
{
	if (action->type == CU_GRAPH_NODE_TYPE_GRAPH)
		cuda_graph_child_drop(action->child);
	else if (action->type == CU_GRAPH_NODE_TYPE_KERNEL &&
	    atomic_fetch_sub(&action->kernel->refs, 1) == 1) {
		free(action->kernel->packed);
		free(action->kernel);
	}
}

static CUresult
pack(struct cuda_graph_action *action, const CUDA_KERNEL_NODE_PARAMS *params,
    const cuda_ptx_entry *entry)
{
	struct cuda_graph_kernel *kernel;
	CUresult result;
	size_t bytes;

	if (__builtin_mul_overflow(entry->nparams, sizeof(void *), &bytes) ||
	    __builtin_add_overflow(bytes, sizeof(*kernel), &bytes))
		return (CUDA_ERROR_OUT_OF_MEMORY);
	kernel = cuda_graph_allocate(1, bytes);
	if (kernel == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	result = cuda_module_pack_params(entry, params->kernelParams,
	    params->extra, &kernel->packed);
	if (result != CUDA_SUCCESS) {
		free(kernel);
		return (result);
	}
	atomic_init(&kernel->refs, 1);
	kernel->params = *params;
	kernel->params.extra = NULL;
	kernel->params.kernelParams = entry->nparams ? kernel->arguments : NULL;
	kernel->bytes = entry->param_bytes;
	for (unsigned i = 0; i < entry->nparams; i++)
		kernel->arguments[i] = kernel->packed + entry->params[i].offset;
	action->type = CU_GRAPH_NODE_TYPE_KERNEL;
	action->kernel = kernel;
	return (CUDA_SUCCESS);
}

static CUresult
make_kernel(struct cuda_graph_action *action,
    const CUDA_KERNEL_NODE_PARAMS *params)
{
	CUfunction func;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (params == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	action->context = cuda_current_context();
	if (action->context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(params->func);
	if (func == NULL)
		result = CUDA_ERROR_INVALID_HANDLE;
	else if (func->module->context != action->context)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else {
		result = cuda_graph_check_launch(action->context, func->entry, params);
		if (result == CUDA_SUCCESS)
			result = pack(action, params, func->entry);
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuGraphAddKernelNode(CUgraphNode *node, CUgraph graph, const CUgraphNode *deps,
    size_t count, const CUDA_KERNEL_NODE_PARAMS *params)
{
	struct cuda_graph_action action = { 0 };
	CUresult result = make_kernel(&action, params);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_graph_add(node, graph, deps, count, &action);
	if (result != CUDA_SUCCESS)
		cuda_graph_drop_action(&action);
	return (result);
}

CUresult
cuGraphKernelNodeGetParams(CUgraphNode node, CUDA_KERNEL_NODE_PARAMS *params)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (params == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	node = cuda_graph_find_node_locked(node);
	if (node == NULL || node->action.type != CU_GRAPH_NODE_TYPE_KERNEL)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		*params = node->action.kernel->params;
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

static CUresult
replace_kernel(CUgraphExec exec, CUgraphNode node,
    const CUDA_KERNEL_NODE_PARAMS *params)
{
	struct cuda_graph_action action = { 0 }, *target = NULL;
	CUresult result = make_kernel(&action, params);

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_graph_lock);
	node = cuda_graph_find_node_locked(node);
	if (node == NULL || node->action.type != CU_GRAPH_NODE_TYPE_KERNEL)
		result = CUDA_ERROR_INVALID_VALUE;
	else if (exec == NULL)
		target = &node->action;
	else
		result = cuda_graph_exec_action_locked(exec, node->action.id, &target);
	if (result == CUDA_SUCCESS && target->context != action.context)
		result = CUDA_ERROR_INVALID_CONTEXT;
	if (result == CUDA_SUCCESS) {
		action.id = target->id;
		cuda_graph_drop_action(target);
		*target = action;
	} else
		cuda_graph_drop_action(&action);
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

CUresult
cuGraphKernelNodeSetParams(CUgraphNode node,
    const CUDA_KERNEL_NODE_PARAMS *params)
{
	return (replace_kernel(NULL, node, params));
}

CUresult
cuGraphExecKernelNodeSetParams(CUgraphExec exec, CUgraphNode node,
    const CUDA_KERNEL_NODE_PARAMS *params)
{
	if (exec == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	return (replace_kernel(exec, node, params));
}

CUresult
cuda_graph_launch_kernel(struct cuda_graph_kernel *kernel, CUstream stream)
{
	const CUDA_KERNEL_NODE_PARAMS *p = &kernel->params;
	void *extra[] = {
		CU_LAUNCH_PARAM_BUFFER_POINTER, kernel->packed,
		CU_LAUNCH_PARAM_BUFFER_SIZE, &kernel->bytes,
		CU_LAUNCH_PARAM_END
	};

	return (cuLaunchKernel(p->func, p->gridDimX, p->gridDimY, p->gridDimZ,
	    p->blockDimX, p->blockDimY, p->blockDimZ, p->sharedMemBytes,
	    stream, NULL, extra));
}
