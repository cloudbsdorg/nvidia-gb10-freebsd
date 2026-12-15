// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cg_test.cu - cuda-native toolchain test input (Track #2433): every call of
// the Cooperative Groups API that ggml-cuda, PyTorch and the CUDA samples
// make, so that a compile of it proves the headers declare them and that the
// device code is what the API says (the toolchain test greps the PTX).

#include <cooperative_groups.h>
#include <cooperative_groups/reduce.h>

namespace cg = cooperative_groups;

// isa: grid_barrier_kernel|atom\.[a-z.]*add\.u32
// isa: grid_barrier_kernel|membar\.gl
// isa: grid_barrier_kernel|bar\.sync
// isa: block_kernel|bar\.sync
// isa: tile_kernel|shfl\.sync\.idx\.b32
// isa: tile_kernel|shfl\.sync\.down\.b32
// isa: tile_kernel|shfl\.sync\.up\.b32
// isa: tile_kernel|shfl\.sync\.bfly\.b32
// isa: tile_kernel|vote\.sync\.ballot\.b32
// isa: reduce_kernel|shfl\.sync\.bfly\.b32
// isa: coalesced_kernel|activemask
// isa: coalesced_kernel|shfl\.sync\.idx\.b32
// isa-no: block_kernel|atom\.
// isa-no: reduce_kernel|atom\.

// The grid barrier of ggml's softmax: every block writes its partial, the
// grid waits, every block reads them all.
extern "C" __global__ void grid_barrier_kernel(float *partial, float *out)
{
	const cg::grid_group g = cg::this_grid();

	if (threadIdx.x == 0)
		partial[blockIdx.x] = (float)blockIdx.x;
	g.sync();
	if (g.thread_rank() == 0) {
		float sum = 0.0f;

		for (unsigned int b = 0; b < gridDim.x; b++)
			sum += partial[b];
		out[0] = sum + (float)g.num_blocks() + (float)g.size() +
		    (float)g.block_rank();
	}
}

extern "C" __global__ void block_kernel(int *out)
{
	cg::thread_block block = cg::this_thread_block();

	out[block.thread_rank()] = (int)block.size() +
	    (int)block.group_index().x + (int)block.thread_index().x +
	    (int)block.dim_threads().x;
	block.sync();
	cg::sync(block);
	cg::wait(block);
}

extern "C" __global__ void tile_kernel(const float *in, float *out, int *iout,
    unsigned long long *lout)
{
	cg::thread_block block = cg::this_thread_block();
	cg::thread_block_tile<32> warp = cg::tiled_partition<32>(block);
	cg::thread_block_tile<8, cg::thread_block_tile<32> > eight =
	    cg::tiled_partition<8>(warp);
	cg::thread_group dynamic = cg::tiled_partition(block, 16);
	const float v = in[threadIdx.x];
	double d = (double)v;

	out[threadIdx.x] = warp.shfl(v, 3) + warp.shfl_down(v, 1) +
	    warp.shfl_up(v, 1) + warp.shfl_xor(v, 1) +
	    (float)warp.shfl(d, 1);
	iout[threadIdx.x] = (int)warp.thread_rank() + (int)warp.size() +
	    (int)eight.thread_rank() + (int)eight.meta_group_rank() +
	    (int)eight.meta_group_size() + (int)dynamic.thread_rank() +
	    (int)dynamic.size() + warp.any(v > 0.0f) + warp.all(v > 0.0f) +
	    (int)warp.ballot(v > 0.0f);
	lout[0] = (unsigned long long)cg::this_grid().thread_rank();
	warp.sync();
	eight.sync();
	dynamic.sync();
}

extern "C" __global__ void reduce_kernel(const int *in, int *out, float *fout)
{
	cg::thread_block_tile<32> warp =
	    cg::tiled_partition<32>(cg::this_thread_block());
	cg::thread_block_tile<4, cg::thread_block> four =
	    cg::tiled_partition<4>(cg::this_thread_block());
	const int v = in[threadIdx.x];

	out[threadIdx.x] = cg::reduce(warp, v, cg::plus<int>()) +
	    cg::reduce(warp, v, cg::less<int>()) +
	    cg::reduce(warp, v, cg::greater<int>()) +
	    cg::reduce(four, v, cg::bit_and<int>()) +
	    cg::reduce(four, v, cg::bit_or<int>()) +
	    cg::reduce(four, v, cg::bit_xor<int>());
	fout[threadIdx.x] = cg::reduce(warp, (float)v, cg::plus<float>());
}

extern "C" __global__ void coalesced_kernel(const int *in, int *out)
{
	if (in[threadIdx.x] > 0) {
		cg::coalesced_group active = cg::coalesced_threads();
		const int v = in[threadIdx.x];

		out[threadIdx.x] = (int)active.thread_rank() +
		    (int)active.size() + active.shfl(v, 0) +
		    active.shfl_down(v, 1) + active.shfl_up(v, 1) +
		    cg::reduce(active, v, cg::plus<int>()) +
		    active.any(v > 1) + active.all(v > 1) +
		    (int)active.ballot(v > 1);
		active.sync();
	}
}
