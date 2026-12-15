// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cg_tile_negative.cu - cuda-native toolchain test input (Track #2433): a
// tile of 3 threads is not one the API has, and must not compile.
// expect-error: a tile has 1, 2, 4, 8, 16 or 32 threads

#include <cooperative_groups.h>

namespace cg = cooperative_groups;

extern "C" __global__ void bad_tile_kernel(int *out)
{
	cg::thread_block_tile<3> tile =
	    cg::tiled_partition<3>(cg::this_thread_block());

	out[threadIdx.x] = (int)tile.thread_rank();
}
