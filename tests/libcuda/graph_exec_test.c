/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "cuda_graph_internal.h"
#include "t.h"

enum { BEFORE = 1, AFTER = 2, RUNS = 2, STEPS = RUNS * 2 };
static int trace[STEPS];
static size_t calls;

static void
record(void *data)
{
	if (calls < STEPS)
		trace[calls] = *(int *)data;
	calls++;
}

static void
bad_graphs(CUgraph graph, CUgraphNode first, CUgraphNode last)
{
	CUgraphExec exec = NULL;
	CUgraphNode node = NULL;
	CUDA_HOST_NODE_PARAMS invalid = { 0 };

	CHECK_EQ(cuGraphAddHostNode(&node, graph, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddHostNode(&node, graph, NULL, 0, &invalid),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphInstantiateWithFlags(NULL, graph, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, NULL, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, ~0ULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddDependencies(graph, &last, &first, 1), CUDA_SUCCESS);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(exec == NULL);
	CHECK_EQ(cuGraphRemoveDependencies(graph, &last, &first, 1), CUDA_SUCCESS);
	cuda_test_graph_oom(0);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0),
	    CUDA_ERROR_OUT_OF_MEMORY);
	cuda_test_graph_oom(1);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(exec == NULL);
}

static void
replay(CUgraphExec exec)
{
	CUcontext ctx = NULL;
	CUstream stream = NULL;

	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuGraphUpload(exec, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuGraphUpload(exec, stream), CUDA_SUCCESS);
	CHECK_EQ(calls, 0);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_SUCCESS);
	CHECK_EQ(calls, STEPS);
	for (size_t i = 0; i < STEPS; i++)
		CHECK_EQ(trace[i], i % 2 == 0 ? BEFORE : AFTER);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphUpload(exec, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(calls, STEPS);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphUpload(exec, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

int
main(void)
{
	CUgraph graph = NULL;
	CUgraphNode first, barrier, last;
	CUgraphNodeType type;
	CUgraphExec exec = NULL;
	int before = BEFORE, after = AFTER;
	CUDA_HOST_NODE_PARAMS host = { .fn = record, .userData = &before };

	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphExecDestroy(NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphLaunch(NULL, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphUpload(NULL, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddHostNode(&first, graph, NULL, 0, &host), CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(first, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_HOST);
	CHECK_EQ(cuGraphAddEmptyNode(&barrier, graph, &first, 1), CUDA_SUCCESS);
	host.userData = &after;
	CHECK_EQ(cuGraphAddHostNode(&last, graph, &barrier, 1, &host), CUDA_SUCCESS);
	bad_graphs(graph, first, last);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	replay(exec);
	return (t_done("graph executable snapshots"));
}
