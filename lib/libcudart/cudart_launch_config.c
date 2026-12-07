/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The configuration of the launch that follows.  The generated code of
 * clang's CUDA mode pushes the configuration of a launch before it makes it
 * and pops it after; the configuration is per thread, so two threads that
 * launch at the same time have their own.
 */
#include <stddef.h>

#include <cuda_runtime_api.h>

#include "cudart_internal.h"

/* The configuration of the launch that follows.  It is per thread: two
 * threads that launch at the same time have their own configuration. */
struct cudart_launch_config {
	dim3 grid;
	dim3 block;
	size_t shared_mem;
	void *stream;
	int pushed;
};

static _Thread_local struct cudart_launch_config launch_config;

unsigned int
__cudaPushCallConfiguration(dim3 gridDim, dim3 blockDim, size_t sharedMem,
    void *stream)
{
	launch_config.grid = gridDim;
	launch_config.block = blockDim;
	launch_config.shared_mem = sharedMem;
	launch_config.stream = stream;
	launch_config.pushed = 1;
	return (0);
}

int
__cudaPopCallConfiguration(dim3 *gridDim, dim3 *blockDim, size_t *sharedMem,
    void **stream)
{
	/* A configuration is popped once, by the launch it was pushed for.
	 * A pop with none pushed is a launch without a configuration. */
	if (!launch_config.pushed)
		return ((int)cudart_fail(cudaErrorInvalidConfiguration,
		    "no launch configuration was pushed for this launch"));
	launch_config.pushed = 0;
	if (gridDim != NULL)
		*gridDim = launch_config.grid;
	if (blockDim != NULL)
		*blockDim = launch_config.block;
	if (sharedMem != NULL)
		*sharedMem = launch_config.shared_mem;
	if (stream != NULL)
		*stream = launch_config.stream;
	return (0);
}
