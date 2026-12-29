/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cuda_graph_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_sync_internal.h"

static CUresult
check_context(CUcontext context)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (context == NULL || cuda_current_context() != context)
		return (CUDA_ERROR_INVALID_CONTEXT);
	return (CUDA_SUCCESS);
}

CUresult
cuGraphAddMemcpyNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, const CUDA_MEMCPY3D *params,
    CUcontext ctx)
{
	struct cuda_graph_action action = {
		.type = CU_GRAPH_NODE_TYPE_MEMCPY, .context = ctx
	};
	CUresult result = check_context(ctx);

	if (result != CUDA_SUCCESS)
		return (result);
	if (params == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	action.copy = *params;
	result = cuda_mem_volume(&action.copy, CUDA_MEM_VALIDATE);
	if (result != CUDA_SUCCESS)
		return (result);
	return (cuda_graph_add(node, graph, deps, count, &action));
}

static CUresult
validate_fill(CUDA_MEMSET_NODE_PARAMS *fill)
{
	size_t size = fill->elementSize;

	if (size != sizeof(unsigned char) && size != sizeof(unsigned short) &&
	    size != sizeof(unsigned int))
		return (CUDA_ERROR_INVALID_VALUE);
	if (fill->width == 0 || fill->height == 0 || fill->width > SIZE_MAX / size)
		return (CUDA_ERROR_INVALID_VALUE);
	if (fill->height == 1)
		fill->pitch = fill->width * size;
	return (cuda_mem_fill_rows(fill->dst, fill->pitch, NULL, size,
	    fill->width, fill->height));
}

CUresult
cuGraphAddMemsetNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, const CUDA_MEMSET_NODE_PARAMS *params,
    CUcontext ctx)
{
	struct cuda_graph_action action = {
		.type = CU_GRAPH_NODE_TYPE_MEMSET, .context = ctx
	};
	CUresult result = check_context(ctx);

	if (result != CUDA_SUCCESS)
		return (result);
	if (params == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	action.fill = *params;
	result = validate_fill(&action.fill);
	if (result != CUDA_SUCCESS)
		return (result);
	return (cuda_graph_add(node, graph, deps, count, &action));
}

static CUresult
add_event(CUgraphNode *node, CUgraph graph, const CUgraphNode *deps,
    size_t count, CUevent event, CUgraphNodeType type)
{
	struct cuda_graph_action action = { .type = type, .event = event };
	struct CUevent_st *held;
	const cuda_sync_ops *ops;
	CUresult result = cuda_sync_enter(&action.context, &ops);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_event_acquire(event, action.context, &held);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_graph_add(node, graph, deps, count, &action);
	cuda_event_release(held);
	return (result);
}

CUresult
cuGraphAddEventRecordNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, CUevent event)
{
	return (add_event(node, graph, deps, count, event,
	    CU_GRAPH_NODE_TYPE_EVENT_RECORD));
}

CUresult
cuGraphAddEventWaitNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, CUevent event)
{
	return (add_event(node, graph, deps, count, event,
	    CU_GRAPH_NODE_TYPE_WAIT_EVENT));
}

/* The caller already holds and has ordered the submission stream. */
CUresult
cuda_graph_run(const struct cuda_graph_action *action, CUstream stream)
{
	const CUDA_MEMSET_NODE_PARAMS *fill = &action->fill;
	CUresult result;

	if (action->context != NULL && action->context != cuda_current_context())
		return (CUDA_ERROR_INVALID_CONTEXT);
	switch (action->type) {
	case CU_GRAPH_NODE_TYPE_KERNEL:
		return (cuda_graph_launch_kernel(action->kernel, stream));
	case CU_GRAPH_NODE_TYPE_HOST:
		action->host.fn(action->host.userData);
		return (CUDA_SUCCESS);
	case CU_GRAPH_NODE_TYPE_MEMCPY:
		return (cuda_mem_volume(&action->copy, CUDA_MEM_EXECUTE));
	case CU_GRAPH_NODE_TYPE_MEMSET:
		return (cuda_mem_fill_rows(fill->dst, fill->pitch, &fill->value,
		    fill->elementSize, fill->width, fill->height));
	case CU_GRAPH_NODE_TYPE_EVENT_RECORD:
		result = cuEventRecord(action->event, stream);
		if (result != CUDA_SUCCESS)
			return (result);
		return (cuEventSynchronize(action->event));
	case CU_GRAPH_NODE_TYPE_WAIT_EVENT:
		return (cuEventSynchronize(action->event));
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
}
