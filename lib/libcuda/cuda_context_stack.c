/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * A thread's binding stack borrows each context. Remove all bindings on
 * teardown, before the context address can be reused by a later creation
 * or primary retain. The registry lock protects both lists and the key.
 */
#include <sys/queue.h>

#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>

#include "cuda_registry_internal.h"

struct binding {
	CUcontext context;
	struct binding *previous;
};

struct context_stack {
	struct binding *top;
	LIST_ENTRY(context_stack) link;
};

static LIST_HEAD(, context_stack) stacks = LIST_HEAD_INITIALIZER(stacks);
static pthread_key_t stack_key;
static bool key_ready;

#ifdef CUDA_NATIVE_TESTING
static _Thread_local bool fail_push;

void
cuda_test_context_stack_oom(void)
{
	fail_push = true;
}
#endif

static void
remove_binding(struct binding **link)
{
	struct binding *old = *link;

	*link = old->previous;
	free(old);
}

static void
stack_destroy(void *data)
{
	struct context_stack *stack = data;

	pthread_mutex_lock(&cuda_registry_lock);
	LIST_REMOVE(stack, link);
	pthread_mutex_unlock(&cuda_registry_lock);
	while (stack->top != NULL)
		remove_binding(&stack->top);
	free(stack);
}

/* Called with the registry locked at final release or destruction.
 * Time: O(threads + bindings). Space: O(1). */
void
cuda_context_unbind_locked(CUcontext context)
{
	struct context_stack *stack;
	struct binding **link;

	LIST_FOREACH(stack, &stacks, link) {
		link = &stack->top;
		while (*link != NULL) {
			if ((*link)->context == context)
				remove_binding(link);
			else
				link = &(*link)->previous;
		}
	}
}

static struct context_stack *
current_stack(void)
{
	return (key_ready ? pthread_getspecific(stack_key) : NULL);
}

/* Resolve the thread binding and validate the handle in one critical
 * section so teardown cannot recycle the address between the two. */
static CUcontext
query_context_locked(CUcontext ctx)
{
	struct context_stack *stack;

	if (ctx == NULL) {
		stack = current_stack();
		if (stack == NULL || stack->top == NULL)
			return (NULL);
		ctx = stack->top->context;
	}
	return (cuda_context_lookup_locked(ctx) != NULL ? ctx : NULL);
}

/* CUDA 3.2 introduced the size_t context ABI used by this SDK. */
#define CUDA_CONTEXT_API_VERSION 3020U

CUresult
cuCtxGetApiVersion(CUcontext ctx, unsigned int *version)
{
	CUresult result;

	if (version == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_registry_lock);
	if (query_context_locked(ctx) == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else
		*version = CUDA_CONTEXT_API_VERSION;
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuCtxGetId(CUcontext ctx, unsigned long long *ctxId)
{
	CUresult result;

	if (ctxId == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_registry_lock);
	ctx = query_context_locked(ctx);
	if (ctx == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else if (ctx->id == 0 && registry.last_context_id == ULLONG_MAX)
		result = CUDA_ERROR_OUT_OF_MEMORY;
	else {
		if (ctx->id == 0)
			ctx->id = ++registry.last_context_id;
		*ctxId = ctx->id;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

static struct context_stack *
new_stack(void)
{
	struct context_stack *stack;

	if (!key_ready) {
		if (pthread_key_create(&stack_key, stack_destroy) != 0)
			return (NULL);
		key_ready = true;
	}
	stack = calloc(1, sizeof(*stack));
	if (stack == NULL)
		return (NULL);
	if (pthread_setspecific(stack_key, stack) != 0) {
		free(stack);
		return (NULL);
	}
	LIST_INSERT_HEAD(&stacks, stack, link);
	return (stack);
}

static CUresult
bind_locked(CUcontext context, bool replace)
{
	struct context_stack *stack = current_stack();
	struct binding *frame;

	if (context == NULL || cuda_context_lookup_locked(context) == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (replace && stack != NULL && stack->top != NULL) {
		stack->top->context = context;
		return (CUDA_SUCCESS);
	}
#ifdef CUDA_NATIVE_TESTING
	if (fail_push) {
		fail_push = false;
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
#endif
	if (stack == NULL)
		stack = new_stack();
	if (stack == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	frame = malloc(sizeof(*frame));
	if (frame == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	frame->previous = stack->top;
	frame->context = context;
	stack->top = frame;
	return (CUDA_SUCCESS);
}

CUcontext
cuda_current_context_locked(void)
{
	struct context_stack *stack = current_stack();

	return (stack != NULL && stack->top != NULL ? stack->top->context : NULL);
}

CUcontext
cuda_current_context(void)
{
	CUcontext context;

	pthread_mutex_lock(&cuda_registry_lock);
	context = cuda_current_context_locked();
	pthread_mutex_unlock(&cuda_registry_lock);
	return (context);
}

CUresult
cuda_registry_current_set(void *context)
{
	struct context_stack *stack;
	CUresult result = CUDA_SUCCESS;

	pthread_mutex_lock(&cuda_registry_lock);
	if (context == NULL) {
		stack = current_stack();
		if (stack != NULL && stack->top != NULL)
			remove_binding(&stack->top);
	} else
		result = bind_locked(context, true);
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuda_context_push_locked(CUcontext context)
{
	return (bind_locked(context, false));
}

CUresult
cuCtxPushCurrent(CUcontext ctx)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_registry_lock);
	result = cuda_context_push_locked(ctx);
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuCtxPopCurrent(CUcontext *pctx)
{
	struct context_stack *stack;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (pctx == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_registry_lock);
	stack = current_stack();
	if (stack == NULL || stack->top == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else {
		*pctx = stack->top->context;
		remove_binding(&stack->top);
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}
