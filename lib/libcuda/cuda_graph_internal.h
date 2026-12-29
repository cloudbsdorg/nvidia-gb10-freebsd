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
	uint64_t id;
	CUcontext context;
	union {
		struct cuda_graph_kernel *kernel;
		CUDA_HOST_NODE_PARAMS host;
		CUDA_MEMCPY3D copy;
		CUDA_MEMSET_NODE_PARAMS fill;
		CUevent event;
		CUgraphExec child;
	};
};

void cuda_graph_child_retain(CUgraphExec child);
void cuda_graph_child_drop(CUgraphExec child);
void cuda_graph_retain_action(const struct cuda_graph_action *action);
void cuda_graph_drop_action(const struct cuda_graph_action *action);
CUresult cuda_graph_launch_kernel(struct cuda_graph_kernel *kernel, CUstream stream);
CUgraphNode cuda_graph_find_node_locked(CUgraphNode node);
CUresult cuda_graph_exec_action_locked(CUgraphExec exec, uint64_t id,
    struct cuda_graph_action **target);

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
