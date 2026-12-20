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
struct cuda_graph_action {
	CUgraphNodeType type;
	CUcontext context;
	union {
		CUDA_HOST_NODE_PARAMS host;
		CUDA_MEMCPY3D copy;
		CUDA_MEMSET_NODE_PARAMS fill;
		CUevent event;
	};
};

CUresult cuda_graph_add(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, const struct cuda_graph_action *action);
CUresult cuda_graph_run(const struct cuda_graph_action *action, CUstream stream);

struct CUgraphNode_st {
	struct cuda_graph_action action;
	size_t index;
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
