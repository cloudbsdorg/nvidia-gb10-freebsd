/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_GRAPH_INTERNAL_H_
#define CUDA_NATIVE_GRAPH_INTERNAL_H_

#include <pthread.h>
#include "cuda_internal.h"

/* Graphs own their nodes and the incoming edges of each node. Only
 * dereference public handles after lookup under cuda_graph_lock. */
struct CUgraphNode_st {
	CUgraphNodeType type;
	size_t index;
	CUDA_HOST_NODE_PARAMS host;
	CUgraphNode *dependencies;
	size_t count;
	CUgraphNode next;
};

struct CUgraph_st {
	CUgraphNode nodes;
	size_t count;
	CUgraph next;
};

#ifdef CUDA_NATIVE_TESTING
void cuda_test_graph_oom(size_t skip);
#endif
void *cuda_graph_allocate(size_t count, size_t size);

extern pthread_mutex_t cuda_graph_lock;
CUgraph cuda_graph_find_locked(CUgraph graph);
CUgraphNode cuda_graph_node_locked(CUgraph graph, CUgraphNode node);

#endif /* CUDA_NATIVE_GRAPH_INTERNAL_H_ */
