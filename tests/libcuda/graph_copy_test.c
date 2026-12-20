/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cuda_graph_internal.h"
#include "t.h"

enum { NODES = 2, EDGES = 1, DOT_BYTES = 1024 };

static void
increment(void *data)
{
	(*(int *)data)++;
}

static void
check_dot(CUgraph graph)
{
	char *path = NULL;
	char text[DOT_BYTES] = { 0 };
	FILE *file;

	CHECK(asprintf(&path, "%s/graph-XXXXXX", getenv("TMPDIR")) > 0);
	if (path == NULL)
		return;
	int fd = mkstemp(path);
	CHECK(fd >= 0);
	if (fd < 0) {
		free(path);
		return;
	}
	close(fd);
	CHECK_EQ(cuGraphDebugDotPrint(graph, NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphDebugDotPrint(NULL, path, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphDebugDotPrint(graph, path, ~0U), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuGraphDebugDotPrint(graph, getenv("TMPDIR"), 0),
	    CUDA_ERROR_OPERATING_SYSTEM);
	CHECK_EQ(cuGraphDebugDotPrint(graph, path, 0), CUDA_SUCCESS);
	file = fopen(path, "r");
	CHECK(file != NULL);
	if (file != NULL) {
		CHECK(fread(text, 1, sizeof(text) - 1, file) > 0);
		CHECK(strstr(text, "digraph") != NULL);
		CHECK(strstr(text, "->") != NULL);
		CHECK(strstr(text, "host") != NULL);
		CHECK(strstr(text, "empty") != NULL);
		fclose(file);
	}
	unlink(path);
	free(path);
}

int
main(void)
{
	CUgraph graph = NULL, clone = NULL;
	CUgraphNode first, second, from, to;
	CUgraphExec exec;
	CUcontext ctx;
	int calls = 0;
	size_t count = EDGES;
	CUDA_HOST_NODE_PARAMS host = { .fn = increment, .userData = &calls };

	CHECK_EQ(cuGraphClone(&clone, graph), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddEmptyNode(&first, graph, NULL, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddHostNode(&second, graph, &first, 1, &host), CUDA_SUCCESS);
	CHECK_EQ(cuGraphClone(NULL, graph), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphClone(&clone, NULL), CUDA_ERROR_INVALID_VALUE);
	/* One graph, one index, one allocation per node and per edge list. */
	enum { ALLOCATIONS = 2 + NODES + EDGES };
	for (size_t i = 0; i < ALLOCATIONS; i++) {
		cuda_test_graph_oom(i);
		CHECK_EQ(cuGraphClone(&clone, graph), CUDA_ERROR_OUT_OF_MEMORY);
		CHECK(clone == NULL);
	}
	CHECK_EQ(cuGraphClone(&clone, graph), CUDA_SUCCESS);
	CHECK(clone != graph);
	CHECK_EQ(cuGraphGetEdges(clone, &from, &to, &count), CUDA_SUCCESS);
	CHECK_EQ(count, EDGES);
	CHECK(from != first && to != second);
	CHECK_EQ(cuGraphRemoveDependencies(graph, &first, &second, EDGES),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphGetEdges(clone, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, EDGES);
	CHECK_EQ(cuGraphGetNodes(clone, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, NODES);
	check_dot(clone);
	CHECK_EQ(cuGraphInstantiateWithFlags(&exec, clone, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(clone), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphLaunch(exec, NULL), CUDA_SUCCESS);
	CHECK_EQ(calls, 1);
	CHECK_EQ(cuGraphExecDestroy(exec), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("graph cloning and DOT"));
}
