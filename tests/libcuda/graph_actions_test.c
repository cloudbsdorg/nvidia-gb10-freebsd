/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"

enum { WIDTH = 3, ROWS = 2, STRIDE = WIDTH + 1, TOTAL = ROWS * STRIDE,
    PATTERN = 0x471b, BAD_SIZE = 3 };

static void
check_memory(CUcontext ctx, CUstream stream)
{
	CUgraph graph = NULL;
	CUgraphExec exec = NULL;
	CUgraphNode fill = NULL, copy = NULL;
	CUgraphNodeType type;
	CUdeviceptr d;
	CUcontext other;
	uint16_t output[TOTAL] = { 0 };
	CUDA_MEMSET_NODE_PARAMS set = { .value = PATTERN, .width = WIDTH,
	    .height = ROWS, .elementSize = sizeof(output[0]),
	    .pitch = STRIDE * sizeof(output[0]) };
	CUDA_MEMCPY3D params = {
		.srcMemoryType = CU_MEMORYTYPE_DEVICE, .srcPitch = set.pitch,
		.dstMemoryType = CU_MEMORYTYPE_HOST, .dstHost = output,
		.dstPitch = set.pitch, .WidthInBytes = WIDTH * sizeof(output[0]),
		.Height = ROWS, .Depth = 1
	};

	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, sizeof(output)), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(d, 0, sizeof(output)), CUDA_SUCCESS);
	set.dst = params.srcDevice = d;
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, NULL, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, &set, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	set.elementSize = BAD_SIZE;
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, &set, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	set.elementSize = sizeof(output[0]);
	set.width = SIZE_MAX;
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, &set, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	set.width = WIDTH;
	set.height++;
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, &set, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	set.height--;
	CHECK_EQ(cuGraphAddMemsetNode(&fill, graph, NULL, 0, &set, ctx),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(fill, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_MEMSET);
	CHECK_EQ(cuGraphAddMemcpyNode(&copy, graph, &fill, 1, NULL, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddMemcpyNode(&copy, graph, &fill, 1, &params, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	params.srcPitch = 0;
	CHECK_EQ(cuGraphAddMemcpyNode(&copy, graph, &fill, 1, &params, ctx),
	    CUDA_ERROR_INVALID_VALUE);
	params.srcPitch = set.pitch;
	CHECK_EQ(cuGraphAddMemcpyNode(&copy, graph, &fill, 1, &params, ctx),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(copy, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_MEMCPY);
	set.value = 0;
	params.dstHost = NULL;
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(output, d, sizeof(output)), CUDA_SUCCESS);
	CHECK_EQ(output[0], 0);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_SUCCESS);
	for (size_t i = 0; i < TOTAL; i++)
		CHECK_EQ(output[i], i % STRIDE < WIDTH ? PATTERN : 0);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
}

static void
check_events(CUstream stream)
{
	CUgraph graph = NULL;
	CUgraphExec exec = NULL;
	CUgraphNode record = NULL, wait = NULL;
	CUgraphNodeType type;
	CUevent event;
	float elapsed = -1;

	CHECK_EQ(cuEventCreate(&event, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddEventRecordNode(&record, graph, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphAddEventWaitNode(&wait, graph, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphAddEventRecordNode(&record, graph, NULL, 0, event),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddEventWaitNode(&wait, graph, &record, 1, event),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(record, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_EVENT_RECORD);
	CHECK_EQ(cuGraphNodeGetType(wait, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_WAIT_EVENT);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&elapsed, event, event), CUDA_SUCCESS);
	CHECK(elapsed == 0);
	CHECK_EQ(cuEventDestroy(event), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
}

/* One context runs a graph: nodes of two contexts are refused when they are
 * added, and a child graph of another context when the graph is made. */
static void
check_two_contexts(CUcontext first)
{
	CUgraph graph = NULL, child = NULL;
	CUgraphExec exec = NULL;
	CUgraphNode node = NULL, nested = NULL;
	CUcontext second;
	CUdeviceptr a, b;
	CUDA_MEMSET_NODE_PARAMS set = { .value = PATTERN, .width = 1,
	    .height = 1, .elementSize = sizeof(uint16_t),
	    .pitch = sizeof(uint16_t) };

	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&a, sizeof(uint16_t)), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&second, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&b, sizeof(uint16_t)), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&child, 0), CUDA_SUCCESS);
	set.dst = b;
	CHECK_EQ(cuGraphAddMemsetNode(&nested, child, NULL, 0, &set, second),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	set.dst = a;
	CHECK_EQ(cuGraphAddMemsetNode(&node, graph, NULL, 0, &set, first),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(second), CUDA_SUCCESS);
	set.dst = b;
	CHECK_EQ(cuGraphAddMemsetNode(&nested, graph, NULL, 0, &set, second),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddChildGraphNode(&nested, graph, NULL, 0, child),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(child), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(a), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(second), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(b), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(second), CUDA_SUCCESS);
}

int
main(void)
{
	CUcontext ctx;
	CUstream stream;

	CHECK_EQ(cuGraphAddEventRecordNode(NULL, NULL, NULL, 0, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphAddMemcpyNode(NULL, NULL, NULL, 0, NULL, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	check_memory(ctx, stream);
	check_events(stream);
	check_two_contexts(ctx);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("graph memory and event actions"));
}
