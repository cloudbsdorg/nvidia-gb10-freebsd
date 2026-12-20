/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Host-side channel format description.
 */
#include <cuda_runtime_api.h>

struct cudaChannelFormatDesc
cudaCreateChannelDesc(int x, int y, int z, int w, enum cudaChannelFormatKind f)
{
	const struct cudaChannelFormatDesc descriptor = {
	    .x = x, .y = y, .z = z, .w = w, .f = f,
	};

	return (descriptor);
}
