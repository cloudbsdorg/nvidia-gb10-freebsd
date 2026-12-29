/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * A graph executable owns its ordered actions independently of the
 * mutable graph. No registry lock is held across a stream wait or callback.
 */
#include <stdbool.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "cuda_graph_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_sync_internal.h"

struct CUgraphExec_st {
	CUgraphExec next;
	atomic_size_t refs;
	pthread_mutex_t launch;
	size_t count;
	struct cuda_graph_action actions[];
};

static CUgraphExec executables;

/* Each graph node has a stable insertion index. Use an explicit stack
 * so even a long chain consumes no recursive call frames. */
struct visit {
	CUgraphNode node;
	struct visit *parent;
	size_t next;
	bool done;
};

/* Expand nested snapshots once at instantiation. A child node owns
 * its private actions, so their original graph IDs cannot be updated
 * through a parent executable. */
static void
append_action(CUgraphExec exec, const struct cuda_graph_action *action)
{
	if (action->type == CU_GRAPH_NODE_TYPE_GRAPH) {
		CUgraphExec child = action->child;

		for (size_t i = 0; i < child->count; i++) {
			exec->actions[exec->count] = child->actions[i];
			exec->actions[exec->count++].id = 0;
		}
	} else if (action->type != CU_GRAPH_NODE_TYPE_EMPTY)
		exec->actions[exec->count++] = *action;
}

static CUresult
visit_node(CUgraphExec exec, struct visit *visits, CUgraphNode root)
{
	struct visit *v = &visits[root->index];

	if (v->done)
		return (CUDA_SUCCESS);
	v->node = root;
	while (v != NULL) {
		CUgraphNode node = v->node;
		if (v->next < node->count) {
			CUgraphNode dep = node->dependencies[v->next++];
			struct visit *child = &visits[dep->index];

			if (child->done)
				continue;
			if (child->node != NULL)
				return (CUDA_ERROR_INVALID_VALUE);
			child->node = dep;
			child->parent = v;
			v = child;
			continue;
		}
		append_action(exec, &node->action);
		v->done = true;
		v = v->parent;
	}
	return (CUDA_SUCCESS);
}

/* Time O(nodes + edges + child actions). Space O(nodes) beyond output. */
static CUresult
snapshot(CUgraphExec exec, CUgraph graph)
{
	struct visit *visits;
	CUresult result = CUDA_SUCCESS;

	if (graph->count == 0)
		return (CUDA_SUCCESS);
	visits = cuda_graph_allocate(graph->count, sizeof(*visits));
	if (visits == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next) {
		result = visit_node(exec, visits, n);
		if (result != CUDA_SUCCESS)
			break;
	}
	free(visits);
	return (result);
}

static CUgraphExec
allocate_snapshot(CUgraph graph)
{
	size_t count = 0;
	const size_t limit = (SIZE_MAX - sizeof(struct CUgraphExec_st)) /
	    sizeof(struct cuda_graph_action);

	for (CUgraphNode n = graph->nodes; n != NULL; n = n->next) {
		size_t extra = n->action.type == CU_GRAPH_NODE_TYPE_GRAPH ?
		    n->action.child->count : 1;

		if (extra > limit - count)
			return (NULL);
		count += extra;
	}
	return (cuda_graph_allocate(1, sizeof(struct CUgraphExec_st) +
	    count * sizeof(struct cuda_graph_action)));
}

/* The actions of a graph and of its child graphs run in one context. */
static int
one_context(const struct CUgraphExec_st *exec)
{
	CUcontext context = NULL;

	for (size_t i = 0; i < exec->count; i++) {
		if (exec->actions[i].context == NULL)
			continue;
		if (context != NULL && exec->actions[i].context != context)
			return (0);
		context = exec->actions[i].context;
	}
	return (1);
}

static CUresult
instantiate(CUgraphExec *out, CUgraph graph)
{
	CUgraphExec exec;
	CUresult result;

	if (graph == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	exec = allocate_snapshot(graph);
	if (exec == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	result = snapshot(exec, graph);
	if (result == CUDA_SUCCESS && !one_context(exec))
		result = CUDA_ERROR_INVALID_VALUE;
	if (result == CUDA_SUCCESS && pthread_mutex_init(&exec->launch, NULL) != 0)
		result = CUDA_ERROR_OUT_OF_MEMORY;
	if (result != CUDA_SUCCESS) {
		free(exec);
		return (result);
	}
	for (size_t i = 0; i < exec->count; i++)
		cuda_graph_retain_action(&exec->actions[i]);
	atomic_init(&exec->refs, 1);
	*out = exec;
	return (CUDA_SUCCESS);
}

CUresult
cuGraphInstantiateWithFlags(CUgraphExec *out, CUgraph graph,
    unsigned long long flags)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (out == NULL || flags != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	result = instantiate(out, cuda_graph_find_locked(graph));
	if (result == CUDA_SUCCESS) {
		(*out)->next = executables;
		executables = *out;
	}
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

static CUgraphExec *
exec_link(CUgraphExec exec)
{
	CUgraphExec *link;

	for (link = &executables; *link != NULL; link = &(*link)->next)
		if (*link == exec)
			break;
	return (link);
}

CUresult
cuda_graph_exec_action_locked(CUgraphExec exec, uint64_t id,
    struct cuda_graph_action **target)
{
	exec = *exec_link(exec);
	if (exec == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (exec->refs != 1)
		return (CUDA_ERROR_NOT_READY);
	for (size_t i = 0; i < exec->count; i++) {
		if (exec->actions[i].id == id) {
			*target = &exec->actions[i];
			return (CUDA_SUCCESS);
		}
	}
	return (CUDA_ERROR_INVALID_VALUE);
}

void
cuda_graph_child_retain(CUgraphExec child)
{
	atomic_fetch_add(&child->refs, 1);
}

void
cuda_graph_child_drop(CUgraphExec exec)
{
	if (--exec->refs == 0) {
		for (size_t i = 0; i < exec->count; i++)
			cuda_graph_drop_action(&exec->actions[i]);
		pthread_mutex_destroy(&exec->launch);
		free(exec);
	}
}

CUresult
cuGraphAddChildGraphNode(CUgraphNode *node, CUgraph graph,
    const CUgraphNode *deps, size_t count, CUgraph child)
{
	struct cuda_graph_action action = { .type = CU_GRAPH_NODE_TYPE_GRAPH };
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (graph == child || node == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_graph_lock);
	result = instantiate(&action.child, cuda_graph_find_locked(child));
	pthread_mutex_unlock(&cuda_graph_lock);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_graph_add(node, graph, deps, count, &action);
	if (result != CUDA_SUCCESS)
		cuda_graph_child_drop(action.child);
	return (result);
}

CUresult
cuGraphExecDestroy(CUgraphExec exec)
{
	CUgraphExec *link;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_graph_lock);
	link = exec_link(exec);
	if (*link == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else {
		*link = exec->next;
		cuda_graph_child_drop(exec);
	}
	pthread_mutex_unlock(&cuda_graph_lock);
	return (result);
}

static CUresult
run_snapshot(CUgraphExec exec, CUstream stream, bool launch)
{
	CUcontext ctx = cuda_current_context();
	struct CUstream_st *held = NULL;
	CUresult result;

	if (ctx == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	pthread_mutex_lock(&exec->launch);
	result = cuda_stream_run_begin(stream, ctx, &held);
	if (result == CUDA_SUCCESS) {
		/* Native actions are ready at instantiation. */
		for (size_t i = 0; launch && i < exec->count; i++) {
			result = cuda_graph_run(&exec->actions[i], stream);
			if (result != CUDA_SUCCESS)
				break;
		}
		cuda_stream_release(held);
	}
	pthread_mutex_unlock(&exec->launch);
	return (result);
}

static CUresult
submit(CUgraphExec exec, CUstream stream, bool launch)
{
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	old = cuda_mem_cancel_off();
	pthread_mutex_lock(&cuda_graph_lock);
	exec = *exec_link(exec);
	if (exec != NULL)
		exec->refs++;
	pthread_mutex_unlock(&cuda_graph_lock);
	if (exec == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else {
		result = run_snapshot(exec, stream, launch);
		pthread_mutex_lock(&cuda_graph_lock);
		cuda_graph_child_drop(exec);
		pthread_mutex_unlock(&cuda_graph_lock);
	}
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuGraphLaunch(CUgraphExec exec, CUstream stream)
{
	return (submit(exec, stream, true));
}

CUresult
cuGraphUpload(CUgraphExec exec, CUstream stream)
{
	return (submit(exec, stream, false));
}
