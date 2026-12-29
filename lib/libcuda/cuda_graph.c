/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Context-independent CUDA graphs and their owned nodes.
 */
#include <stdlib.h>
#include <string.h>

#include "cuda_graph_internal.h"

pthread_mutex_t cuda_graph_lock = PTHREAD_MUTEX_INITIALIZER;
static CUgraph graphs;
/* Executable updates match the original node even if its storage is reused. */
static uint64_t last_node_id;

#ifdef CUDA_NATIVE_TESTING
static _Thread_local size_t fail_after = SIZE_MAX;

void
cuda_test_graph_oom(size_t skip)
{
	fail_after = skip;
}
#endif

void *
cuda_graph_allocate(size_t count, size_t size)
{
#ifdef CUDA_NATIVE_TESTING
	if (fail_after != SIZE_MAX && fail_after-- == 0)
		return (NULL);
#endif
	return (calloc(count, size));
}

static CUgraph *
graph_link(CUgraph graph)
{
	CUgraph *link;

	for (link = &graphs; *link != NULL; link = &(*link)->next)
		if (*link == graph)
			break;
	return (link);
}

CUgraph
cuda_graph_find_locked(CUgraph graph)
{
	return (*graph_link(graph));
}

CUgraphNode
cuda_graph_node_locked(CUgraph graph, CUgraphNode node)
{
	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next)
		if (n == node)
			return (n);
	return (NULL);
}

CUresult
cuGraphCreate(CUgraph *graph, unsigned int flags)
{
	CUgraph created;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (graph == NULL || flags != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	created = cuda_graph_allocate(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	pthread_mutex_lock(&cuda_graph_lock);
	created->next = graphs;
	graphs = created;
	*graph = created;
	pthread_mutex_unlock(&cuda_graph_lock);
	return (CUDA_SUCCESS);
}

static void
free_graph(CUgraph graph)
{
	CUgraphNode node;

	while ((node = graph->nodes) != NULL) {
		graph->nodes = node->next;
		cuda_graph_drop_action(&node->action);
		free(node->dependencies);
		free(node);
	}
	free(graph);
}

static CUresult
clone_nodes(CUgraph original, CUgraph copy, CUgraphNode *index)
{
	for (CUgraphNode n = original->nodes; n != NULL; n = n->next) {
		CUgraphNode cloned = cuda_graph_allocate(1, sizeof(*cloned));

		if (cloned == NULL)
			return (CUDA_ERROR_OUT_OF_MEMORY);
		cloned->action = n->action;
		cuda_graph_retain_action(&cloned->action);
		cloned->action.id = ++last_node_id;
		cloned->index = n->index;
		index[n->index] = cloned;
		cloned->next = copy->nodes;
		copy->nodes = cloned;
		copy->count++;
	}
	return (CUDA_SUCCESS);
}

/* Resolve edges only after every destination has a new handle. */
static CUresult
clone_edges(CUgraph original, CUgraphNode *index)
{
	for (CUgraphNode n = original->nodes; n != NULL; n = n->next) {
		CUgraphNode cloned = index[n->index];

		if (n->count == 0)
			continue;
		cloned->dependencies = cuda_graph_allocate(n->count,
		    sizeof(*cloned->dependencies));
		if (cloned->dependencies == NULL)
			return (CUDA_ERROR_OUT_OF_MEMORY);
		for (size_t i = 0; i < n->count; i++)
			cloned->dependencies[i] = index[n->dependencies[i]->index];
		cloned->count = n->count;
	}
	return (CUDA_SUCCESS);
}

/* Return an unpublished graph. Time and space O(nodes + edges). */
static CUresult
clone_locked(CUgraph *out, CUgraph original)
{
	CUgraphNode *index = NULL;
	CUgraph copy;
	CUresult result = CUDA_SUCCESS;

	if (original == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (original->count > UINT64_MAX - last_node_id)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	copy = cuda_graph_allocate(1, sizeof(*copy));
	if (copy == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (original->count != 0) {
		index = cuda_graph_allocate(original->count, sizeof(*index));
		result = index == NULL ? CUDA_ERROR_OUT_OF_MEMORY :
		    clone_nodes(original, copy, index);
		if (result == CUDA_SUCCESS)
			result = clone_edges(original, index);
		free(index);
	}
	if (result != CUDA_SUCCESS)
		free_graph(copy);
	else
		*out = copy;
	return (result);
}

CUresult
cuGraphClone(CUgraph *out, CUgraph original)
{
	CUgraph copy;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (out == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	result = clone_locked(&copy, cuda_graph_find_locked(original));
	if (result == CUDA_SUCCESS) {
		copy->next = graphs;
		graphs = copy;
		*out = copy;
	}
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

CUresult
cuGraphDestroy(CUgraph graph)
{
	CUgraph *link;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_graph_lock);
	link = graph_link(graph);
	graph = *link;
	if (graph != NULL)
		*link = graph->next;
	pthread_mutex_unlock(&cuda_graph_lock);
	if (graph == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	free_graph(graph);
	return (CUDA_SUCCESS);
}

/* Every dependency must belong to this graph and occur exactly once.
 * A newly created node has no successors, so it cannot close a cycle. */
static int
valid_dependencies(CUgraph graph, const CUgraphNode *deps, size_t count)
{
	if (count > graph->count || (count != 0 && deps == NULL))
		return (0);
	for (size_t i = 0; i < count; i++) {
		if (cuda_graph_node_locked(graph, deps[i]) == NULL)
			return (0);
		for (size_t j = 0; j < i; j++)
			if (deps[j] == deps[i])
				return (0);
	}
	return (1);
}

/* One context runs a graph: a node bound to another context than the nodes
 * already in it could never run with them. */
static int
context_conflict(CUgraph graph, const struct cuda_graph_action *action)
{
	if (action->context == NULL)
		return (0);
	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next)
		if (n->action.context != NULL &&
		    n->action.context != action->context)
			return (1);
	return (0);
}

static CUresult
add_node(CUgraphNode *out, CUgraph graph, const CUgraphNode *deps, size_t count,
    const struct cuda_graph_action *action)
{
	CUgraphNode node;

	if (graph == NULL || !valid_dependencies(graph, deps, count) ||
	    context_conflict(graph, action))
		return (CUDA_ERROR_INVALID_VALUE);
	if (last_node_id == UINT64_MAX)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	node = cuda_graph_allocate(1, sizeof(*node));
	if (node == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (count != 0) {
		node->dependencies = cuda_graph_allocate(count, sizeof(*deps));
		if (node->dependencies == NULL) {
			free(node);
			return (CUDA_ERROR_OUT_OF_MEMORY);
		}
		memcpy(node->dependencies, deps, count * sizeof(*deps));
	}
	node->count = count;
	node->index = graph->count;
	node->action = *action;
	node->action.id = ++last_node_id;
	node->next = graph->nodes;
	graph->nodes = node;
	graph->count++;
	*out = node;
	return (CUDA_SUCCESS);
}

CUresult
cuda_graph_add(CUgraphNode *node, CUgraph graph, const CUgraphNode *deps,
    size_t count, const struct cuda_graph_action *action)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (node == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	result = add_node(node, cuda_graph_find_locked(graph), deps, count, action);
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

CUresult
cuGraphAddEmptyNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *dependencies, size_t count)
{
	struct cuda_graph_action action = { .type = CU_GRAPH_NODE_TYPE_EMPTY };

	return (cuda_graph_add(node, graph, dependencies, count, &action));
}

CUresult
cuGraphAddHostNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *dependencies, size_t count,
    const CUDA_HOST_NODE_PARAMS *params)
{
	struct cuda_graph_action action = { .type = CU_GRAPH_NODE_TYPE_HOST };

	if (params == NULL || params->fn == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	action.host = *params;
	return (cuda_graph_add(node, graph, dependencies, count, &action));
}

static void
list_nodes(CUgraph graph, CUgraphNode *nodes, size_t *count)
{
	size_t copied = 0;

	if (nodes == NULL) {
		*count = graph->count;
		return;
	}
	for (CUgraphNode n = graph->nodes; n != NULL && copied < *count;
	    n = n->next)
		nodes[copied++] = n;
	for (size_t i = copied; i < *count; i++)
		nodes[i] = NULL;
	*count = copied;
}

CUresult
cuGraphGetNodes(CUgraph graph, CUgraphNode *nodes, size_t *count)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	graph = cuda_graph_find_locked(graph);
	if (graph == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		list_nodes(graph, nodes, count);
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

CUgraphNode
cuda_graph_find_node_locked(CUgraphNode node)
{
	for (CUgraph graph = graphs; graph != NULL; graph = graph->next)
		if (cuda_graph_node_locked(graph, node) != NULL)
			return (node);
	return (NULL);
}

CUresult
cuGraphNodeGetType(CUgraphNode node, CUgraphNodeType *type)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (type == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	node = cuda_graph_find_node_locked(node);
	if (node == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		*type = node->action.type;
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}
