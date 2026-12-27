/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The fake provider, the launch backend: it records a launch and hands it to
 * the executor a test installed.
 */
#include <pthread.h>

#include "cuda_internal.h"
#include "cuda_fake_internal.h"

/*
 * The fake launch: it runs nothing.  It counts the launch and hands it to
 * the executor a test installed, which plays the part of the GPU: it reads
 * the parameter buffer the library packed and does with the device memory
 * what the kernel would.  Without an executor a launch succeeds and does
 * nothing, like a kernel that writes no memory.
 */
static pthread_mutex_t fake_launch_lock = PTHREAD_MUTEX_INITIALIZER;
static cuda_fake_executor fake_executor;
static void *fake_executor_user;
static unsigned fake_launches;
static int fake_host_pages;

static void
set_executor(cuda_fake_executor executor, void *user, int host_pages)
{
	pthread_mutex_lock(&fake_launch_lock);
	fake_executor = executor;
	fake_executor_user = user;
	fake_host_pages = executor != NULL && host_pages;
	pthread_mutex_unlock(&fake_launch_lock);
}

void
cuda_fake_set_executor(cuda_fake_executor executor, void *user)
{
	set_executor(executor, user, 0);
}

#ifdef CUDA_NATIVE_TESTING
void
cuda_fake_set_host_executor(cuda_fake_executor executor, void *user)
{
	set_executor(executor, user, 1);
}
#endif

int
cuda_fake_uses_host_pages(void)
{
	int enabled;

	pthread_mutex_lock(&fake_launch_lock);
	enabled = fake_host_pages;
	pthread_mutex_unlock(&fake_launch_lock);
	return (enabled);
}

unsigned
cuda_fake_launch_count(void)
{
	unsigned count;

	pthread_mutex_lock(&fake_launch_lock);
	count = fake_launches;
	pthread_mutex_unlock(&fake_launch_lock);
	return (count);
}

static CUresult
fake_module_load(void *context, const cuda_module_image *image, void **module)
{
	(void)context;
	if (image == NULL || module == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* Nothing to keep: the shared code holds the module. */
	*module = NULL;
	return (CUDA_SUCCESS);
}

static CUresult
fake_module_unload(void *module)
{
	(void)module;
	return (CUDA_SUCCESS);
}

static CUresult
fake_launch(void *context, void *module, const cuda_launch_request *request)
{
	cuda_fake_executor executor;
	void *user;

	(void)module;
	if (context == NULL || request == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&fake_launch_lock);
	fake_launches++;
	executor = fake_executor;
	user = fake_executor_user;
	pthread_mutex_unlock(&fake_launch_lock);
	if (executor == NULL)
		return (CUDA_SUCCESS);
	return (executor(request, user));
}

const cuda_launch_ops cuda_fake_launch_ops = {
	.needs_code = 0,
	.module_load = fake_module_load,
	.module_unload = fake_module_unload,
	.launch = fake_launch
};
