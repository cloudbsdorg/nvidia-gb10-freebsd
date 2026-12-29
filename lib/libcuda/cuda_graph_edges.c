/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Edit and enumerate ordinary graph dependencies under the graph lock.
 */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_graph_internal.h"

static size_t
edge_index(CUgraphNode from, CUgraphNode to)
{
	size_t i;

	for (i = 0; i < to->count; i++)
		if (to->dependencies[i] == from)
			break;
	return (i);
}

static bool
valid_pair(CUgraph graph, CUgraphNode from, CUgraphNode to, bool add)
{
	if (from == to || cuda_graph_node_locked(graph, from) == NULL ||
	    cuda_graph_node_locked(graph, to) == NULL)
		return (false);
	return ((edge_index(from, to) == to->count) == add);
}

/* Reject duplicates in the input as well as in the existing edge set. */
static bool
valid_batch(CUgraph graph, const CUgraphNode *from, const CUgraphNode *to,
    size_t count, bool add)
{
	if (graph == NULL || from == NULL || to == NULL)
		return (false);
	if (graph->count == 0 || count / graph->count >= graph->count)
		return (false);
	for (size_t i = 0; i < count; i++) {
		if (!valid_pair(graph, from[i], to[i], add))
			return (false);
		for (size_t j = 0; j < i; j++)
			if (from[i] == from[j] && to[i] == to[j])
				return (false);
	}
	return (true);
}

/* Reserve once per destination. If any allocation fails, earlier arrays
 * have more space but their counts and contents are unchanged. */
static CUresult
reserve_edges(CUgraph graph, const CUgraphNode *to, size_t count)
{
	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next) {
		CUgraphNode *deps;
		size_t extra = 0;

		for (size_t i = 0; i < count; i++)
			if (to[i] == n)
				extra++;
		if (extra == 0)
			continue;
		deps = cuda_graph_allocate(n->count + extra, sizeof(*deps));
		if (deps == NULL)
			return (CUDA_ERROR_OUT_OF_MEMORY);
		if (n->count != 0)
			memcpy(deps, n->dependencies, n->count * sizeof(*deps));
		free(n->dependencies);
		n->dependencies = deps;
	}
	return (CUDA_SUCCESS);
}

static CUresult
edit_locked(CUgraph graph, const CUgraphNode *from, const CUgraphNode *to,
    size_t count, bool add)
{
	CUresult result;

	if (count == 0 && graph != NULL)
		return (CUDA_SUCCESS);
	if (!valid_batch(graph, from, to, count, add))
		return (CUDA_ERROR_INVALID_VALUE);
	if (add) {
		result = reserve_edges(graph, to, count);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	for (size_t i = 0; i < count; i++) {
		CUgraphNode n = to[i];

		if (add)
			n->dependencies[n->count++] = from[i];
		else {
			size_t index = edge_index(from[i], n);

			n->dependencies[index] = n->dependencies[--n->count];
		}
	}
	return (CUDA_SUCCESS);
}

static CUresult
edit_edges(CUgraph graph, const CUgraphNode *from, const CUgraphNode *to,
    size_t count, bool add)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_graph_lock);
	result = edit_locked(cuda_graph_find_locked(graph), from, to, count, add);
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

CUresult
cuGraphAddDependencies(CUgraph graph, const CUgraphNode *from,
    const CUgraphNode *to, size_t count)
{
	return (edit_edges(graph, from, to, count, true));
}

CUresult
cuGraphRemoveDependencies(CUgraph graph, const CUgraphNode *from,
    const CUgraphNode *to, size_t count)
{
	return (edit_edges(graph, from, to, count, false));
}

static size_t
list_edges(CUgraph graph, CUgraphNode *from, CUgraphNode *to, size_t capacity)
{
	size_t used = 0;

	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next) {
		if (from == NULL) {
			used += n->count;
			continue;
		}
		for (size_t i = 0; i < n->count && used < capacity; i++) {
			from[used] = n->dependencies[i];
			to[used++] = n;
		}
	}
	for (size_t i = used; i < capacity; i++)
		from[i] = to[i] = NULL;
	return (used);
}

CUresult
cuGraphGetEdges(CUgraph graph, CUgraphNode *from, CUgraphNode *to, size_t *count)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (count == NULL || (from == NULL) != (to == NULL))
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	graph = cuda_graph_find_locked(graph);
	if (graph == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		*count = list_edges(graph, from, to, from == NULL ? 0 : *count);
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}
