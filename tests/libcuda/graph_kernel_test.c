/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"
#include "cuda_graph_internal.h"

static const char image[] =
    ".version 7.8\n.target sm_80\n.address_size 64\n"
    ".visible .entry run(.param .u32 value)\n{\n ret;\n}\n";
enum { ORIGINAL = 17, EDITED = 29 };

static CUresult
capture(const cuda_launch_request *request, void *user)
{
	if (request->param_bytes != sizeof(unsigned))
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy(user, request->params, sizeof(unsigned));
	return (CUDA_SUCCESS);
}

static void
check_params(CUgraphNode node, CUfunction function, unsigned expected)
{
	CUDA_KERNEL_NODE_PARAMS saved = { 0 };

	CHECK_EQ(cuGraphKernelNodeGetParams(node, &saved), CUDA_SUCCESS);
	CHECK(saved.func == function);
	CHECK(saved.kernelParams != NULL);
	if (saved.kernelParams != NULL)
		CHECK_EQ(*(unsigned *)saved.kernelParams[0], expected);
}

static void
check_invalid(CUgraph graph, CUDA_KERNEL_NODE_PARAMS params)
{
	CUgraphNode node = NULL;
	CUDA_KERNEL_NODE_PARAMS out;
	void *extra[] = { CU_LAUNCH_PARAM_END };
	size_t count = 1;

	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	params.extra = extra;
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params),
	    CUDA_ERROR_INVALID_VALUE);
	params.extra = NULL;
	params.gridDimX = 0;
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params),
	    CUDA_ERROR_INVALID_VALUE);
	params.gridDimX = 1;
	params.kernelParams = NULL;
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params),
	    CUDA_ERROR_INVALID_VALUE);
	params.func = NULL;
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuGraphAddEmptyNode(&node, graph, NULL, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphKernelNodeGetParams(node, &out), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphKernelNodeGetParams(node, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphKernelNodeSetParams(node, NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_packed(CUDA_KERNEL_NODE_PARAMS params, CUgraphExec unrelated)
{
	CUgraph graph;
	CUgraphNode node;
	CUcontext other;
	unsigned value = EDITED;
	size_t bytes = sizeof(value);
	void *extra[] = {
		CU_LAUNCH_PARAM_BUFFER_POINTER, &value,
		CU_LAUNCH_PARAM_BUFFER_SIZE, &bytes,
		CU_LAUNCH_PARAM_END
	};

	params.kernelParams = NULL;
	params.extra = extra;
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params), CUDA_SUCCESS);
	value = ORIGINAL;
	check_params(node, params.func, EDITED);
	CHECK_EQ(cuGraphExecKernelNodeSetParams(unrelated, node, &params),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphKernelNodeSetParams(node, &params),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	bytes--;
	CHECK_EQ(cuGraphKernelNodeSetParams(node, &params), CUDA_ERROR_INVALID_VALUE);
	check_params(node, params.func, EDITED);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphKernelNodeGetParams(node, &params), CUDA_ERROR_INVALID_VALUE);
}

int
main(void)
{
	CUcontext ctx;
	CUgraph graph;
	CUgraphExec exec;
	CUmodule mod;
	CUgraphNode node;
	CUgraphNodeType type;
	unsigned value = ORIGINAL, observed = 0;
	void *args[] = { &value };
	CUDA_KERNEL_NODE_PARAMS params = {
		.gridDimX = 1, .gridDimY = 1, .gridDimZ = 1,
		.blockDimX = 1, .blockDimY = 1, .blockDimZ = 1,
		.kernelParams = args
	};

	CHECK_EQ(cuGraphAddKernelNode(&node, NULL, NULL, 0, &params),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphKernelNodeGetParams(NULL, &params),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddKernelNode(&node, NULL, NULL, 0, &params),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&mod, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&params.func, mod, "run"), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	cuda_fake_set_executor(capture, &observed);
	cuda_test_graph_oom(0);
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params),
	    CUDA_ERROR_OUT_OF_MEMORY);
	check_invalid(graph, params);
	CHECK_EQ(cuGraphAddKernelNode(&node, graph, NULL, 0, &params), CUDA_SUCCESS);
	CHECK_EQ(cuGraphNodeGetType(node, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_KERNEL);
	value = EDITED;
	check_params(node, params.func, ORIGINAL);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, graph, 0), CUDA_SUCCESS);
	check_packed(params, exec);
	CHECK_EQ(cuGraphKernelNodeSetParams(node, &params), CUDA_SUCCESS);
	value = ORIGINAL;
	check_params(node, params.func, EDITED);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_SUCCESS);
	CHECK_EQ(observed, ORIGINAL);
	params.blockDimX = 0;
	CHECK_EQ(cuGraphKernelNodeSetParams(node, &params), CUDA_ERROR_INVALID_VALUE);
	check_params(node, params.func, EDITED);
	params.blockDimX = 1;
	CHECK_EQ(cuGraphExecKernelNodeSetParams(NULL, node, &params),
	    CUDA_ERROR_INVALID_VALUE);
	value = EDITED;
	CHECK_EQ(cuGraphExecKernelNodeSetParams(exec, node, &params), CUDA_SUCCESS);
	value = ORIGINAL;
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphExecKernelNodeSetParams(exec, node, &params),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_SUCCESS);
	CHECK_EQ(observed, EDITED);
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuModuleUnload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("graph kernel argument ownership"));
}
