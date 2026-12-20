/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"
#include "cuda_graph_internal.h"

enum { INSERT_ALLOCATIONS = 2, NODE_COUNT = 2, CAPACITY = NODE_COUNT + 1 };

static void
check_nodes(CUgraph graph, CUgraphNode first, CUgraphNode second)
{
	CUgraphNode nodes[CAPACITY] = { first, first, first };
	CUgraphNodeType type;
	size_t count = 0;

	CHECK_EQ(cuGraphGetNodes(graph, NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, NODE_COUNT);
	count = 1;
	CHECK_EQ(cuGraphGetNodes(graph, nodes, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK(nodes[0] == first || nodes[0] == second);
	CHECK(nodes[1] == first);
	count = CAPACITY;
	CHECK_EQ(cuGraphGetNodes(graph, nodes, &count), CUDA_SUCCESS);
	CHECK_EQ(count, NODE_COUNT);
	CHECK(nodes[0] != nodes[1]);
	CHECK(nodes[0] == first || nodes[0] == second);
	CHECK(nodes[1] == first || nodes[1] == second);
	CHECK(nodes[NODE_COUNT] == NULL);
	CHECK_EQ(cuGraphNodeGetType(NULL, &type), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphNodeGetType(first, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphNodeGetType(first, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_GRAPH_NODE_TYPE_EMPTY);
}

static void
check_dependencies(CUgraph graph, CUgraphNode first)
{
	CUgraph other = NULL;
	CUgraphNode node = NULL, foreign = NULL;
	CUgraphNode duplicate[] = { first, first };
	size_t count = 0;

	CHECK_EQ(cuGraphCreate(&other, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddEmptyNode(&foreign, other, NULL, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddEmptyNode(NULL, graph, NULL, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddEmptyNode(&node, graph, NULL, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddEmptyNode(&node, graph, &foreign, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddEmptyNode(&node, graph, duplicate, NODE_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddEmptyNode(&node, graph, &first, SIZE_MAX),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(node == NULL);
	CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK_EQ(cuGraphDestroy(other), CUDA_SUCCESS);
}

static void
check_failures(CUgraph graph, CUgraphNode first)
{
	CUgraph empty = NULL;
	CUgraphNode output = NULL, duplicate[] = { first, first };
	size_t count = 0;

	cuda_test_graph_oom(0);
	CHECK_EQ(cuGraphCreate(&empty, 0), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(empty == NULL);
	CHECK_EQ(cuGraphAddEmptyNode(&output, graph, duplicate, NODE_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	/* The node and its copied dependency list are separate allocations. */
	for (size_t skip = 0; skip < INSERT_ALLOCATIONS; skip++) {
		cuda_test_graph_oom(skip);
		CHECK_EQ(cuGraphAddEmptyNode(&output, graph, &first, 1),
		    CUDA_ERROR_OUT_OF_MEMORY);
		CHECK(output == NULL);
		CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_SUCCESS);
		CHECK_EQ(count, NODE_COUNT);
	}
}

static void
check_edges(CUgraph graph, CUgraphNode first, CUgraphNode second)
{
	CUgraphNode from[CAPACITY] = { first, first, first };
	CUgraphNode to[CAPACITY] = { second, second, second };
	CUgraphNode third = NULL;
	size_t count = 0;

	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetEdges(graph, from, NULL, &count), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, to, &count), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK_EQ(cuGraphAddDependencies(graph, from, to, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphRemoveDependencies(graph, from, to, 1), CUDA_SUCCESS);
	CHECK_EQ(cuGraphRemoveDependencies(graph, from, to, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddDependencies(graph, NULL, to, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphRemoveDependencies(graph, from, NULL, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddDependencies(graph, NULL, NULL, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphAddDependencies(graph, from, from, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddDependencies(graph, from, to, NODE_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuGraphAddEmptyNode(&third, graph, NULL, 0), CUDA_SUCCESS);
	from[1] = second;
	to[0] = to[1] = third;
	cuda_test_graph_oom(0);
	CHECK_EQ(cuGraphAddDependencies(graph, from, to, NODE_COUNT),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuGraphAddDependencies(graph, from, to, NODE_COUNT), CUDA_SUCCESS);
	count = 1;
	CHECK_EQ(cuGraphGetEdges(graph, from, to, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK(to[0] == third);
	count = CAPACITY;
	CHECK_EQ(cuGraphGetEdges(graph, from, to, &count), CUDA_SUCCESS);
	CHECK_EQ(count, NODE_COUNT);
	CHECK(to[0] == third && to[1] == third);
	CHECK(from[0] != from[1]);
	CHECK(from[NODE_COUNT] == NULL && to[NODE_COUNT] == NULL);
	to[1] = NULL;
	CHECK_EQ(cuGraphRemoveDependencies(graph, from, to, NODE_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, NODE_COUNT);
	to[1] = third;
	CHECK_EQ(cuGraphRemoveDependencies(graph, from, to, NODE_COUNT),
	    CUDA_SUCCESS);
	CHECK_EQ(cuGraphGetEdges(graph, NULL, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
}

int
main(void)
{
	CUgraph graph = NULL;
	CUgraphNode first = NULL, second = NULL;
	CUgraphNodeType type;
	size_t count = CAPACITY;

	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphDestroy(NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphNodeGetType(NULL, &type), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphGetNodes(NULL, NULL, &count), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuGraphAddEmptyNode(&first, NULL, NULL, 0),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphCreate(NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphCreate(&graph, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(graph == NULL);
	CHECK_EQ(cuGraphCreate(&graph, 0), CUDA_SUCCESS);
	CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_SUCCESS);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuGraphAddEmptyNode(&first, graph, NULL, 0), CUDA_SUCCESS);
	check_dependencies(graph, first);
	CHECK_EQ(cuGraphAddEmptyNode(&second, graph, &first, 1), CUDA_SUCCESS);
	check_nodes(graph, first, second);
	check_failures(graph, first);
	check_edges(graph, first, second);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_SUCCESS);
	CHECK_EQ(cuGraphDestroy(graph), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphGetNodes(graph, NULL, &count), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphNodeGetType(first, &type), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGraphAddEmptyNode(&first, graph, NULL, 0),
	    CUDA_ERROR_INVALID_VALUE);
	return (t_done("graph lifetime and empty nodes"));
}
