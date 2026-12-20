/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "cuda_graph_internal.h"
#include "t.h"

static void
increment(void *data)
{
	(*(int *)data)++;
}

int
main(void)
{
	CUgraph graph, parent, outer, clone;
	CUgraphNode original, nested, node, more;
	CUgraphExec exec;
	CUgraphNodeType kind;
	CUcontext ctx;
	int calls = 0;
	size_t count = 0;
	CUDA_HOST_NODE_PARAMS params = { .fn = increment, .userData = &calls };

	CHECK_EQ(cuGraphAddChildGraphNode(NULL, NULL, NULL, 0, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&parent, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&outer, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddHostNode(&original, graph, NULL, 0, &params),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddChildGraphNode(&node, parent, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddChildGraphNode(&node, parent, NULL, 0, parent),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddChildGraphNode(&node, parent, &original, 1, graph),
	    CUDA_ERROR_INVALID_VALUE);
	cuda_test_graph_oom(0);
	CHECK_EQ(cuGraphAddChildGraphNode(&node, parent, NULL, 0, graph),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(cuGraphGetNodes(parent, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuGraphAddChildGraphNode(&node, parent, NULL, 0, graph),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(node, &kind), CUDA_SUCCESS);
	CHECK_EQ(kind, CU_GRAPH_NODE_TYPE_GRAPH);
	CHECK_EQ(cuGraphAddHostNode(&more, graph, &original, 1, &params),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddChildGraphNode(&nested, outer, NULL, 0, parent),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(parent), CUDA_SUCCESS);
	CHECK_EQ(cuGraphClone(&clone, outer), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(outer), CUDA_SUCCESS);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, clone, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(clone), CUDA_SUCCESS);
	CHECK_EQ(calls, 0);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_SUCCESS);
	CHECK_EQ(calls, 1);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("child graph snapshots"));
}
