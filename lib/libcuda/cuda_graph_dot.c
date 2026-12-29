/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Render only topology and node kinds. Never print handles, argument
 * values or host addresses. Release the graph lock before file I/O.
 */
#include <stdio.h>
#include <stdlib.h>

#include "cuda_graph_internal.h"

static const char *
node_kind(CUgraphNodeType type)
{
	switch (type) {
	case CU_GRAPH_NODE_TYPE_KERNEL:
		return ("kernel");
	case CU_GRAPH_NODE_TYPE_MEMCPY:
		return ("copy");
	case CU_GRAPH_NODE_TYPE_MEMSET:
		return ("fill");
	case CU_GRAPH_NODE_TYPE_HOST:
		return ("host");
	case CU_GRAPH_NODE_TYPE_EVENT_RECORD:
		return ("record");
	case CU_GRAPH_NODE_TYPE_WAIT_EVENT:
		return ("wait");
	case CU_GRAPH_NODE_TYPE_GRAPH:
		return ("child");
	case CU_GRAPH_NODE_TYPE_EMPTY:
		return ("empty");
	default:
		return ("unknown");
	}
}

static CUresult
render(CUgraph graph, FILE *out)
{
	if (graph == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	fputs("digraph cuda {\n", out);
	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next) {
		fprintf(out, "  n%zu [label=\"%s\"];\n", n->index,
		    node_kind(n->action.type));
		for (size_t i = 0; i < n->count; i++)
			fprintf(out, "  n%zu -> n%zu;\n",
			    n->dependencies[i]->index, n->index);
	}
	fputs("}\n", out);
	return (ferror(out) ? CUDA_ERROR_OUT_OF_MEMORY : CUDA_SUCCESS);
}

static CUresult
save_dot(const char *path, const char *text, size_t size)
{
	FILE *out = fopen(path, "w");
	size_t written;

	if (out == NULL)
		return (CUDA_ERROR_OPERATING_SYSTEM);
	written = fwrite(text, 1, size, out);
	if (fclose(out) != 0 || written != size)
		return (CUDA_ERROR_OPERATING_SYSTEM);
	return (CUDA_SUCCESS);
}

CUresult
cuGraphDebugDotPrint(CUgraph graph, const char *path, unsigned int flags)
{
	char *text = NULL;
	size_t size = 0;
	FILE *buffer;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (path == NULL || *path == '\0')
		return (CUDA_ERROR_INVALID_VALUE);
	if (flags != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	buffer = open_memstream(&text, &size);
	if (buffer == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	pthread_mutex_lock(&cuda_graph_lock);
	result = render(cuda_graph_find_locked(graph), buffer);
	pthread_mutex_unlock(&cuda_graph_lock);
	if (fclose(buffer) != 0)
		result = CUDA_ERROR_OUT_OF_MEMORY;
	if (result == CUDA_SUCCESS)
		result = save_dot(path, text, size);
	free(text);
	return (result);
}
