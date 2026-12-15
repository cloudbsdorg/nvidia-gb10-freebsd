/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_native/cg/base.h - cuda-native SDK (Track #2433): the groups of the
 * Cooperative Groups API that are not tiles: thread_group, thread_block and
 * grid_group, the grid barrier they share, and the free functions this_grid,
 * this_thread_block, sync and wait.  Written from the public Cooperative
 * Groups chapter of the CUDA Programming Guide.  <cooperative_groups.h> is the
 * header to include.
 *
 * What is different from the reference implementation, on purpose:
 *
 *   - grid_group::sync() is a barrier on two counters this header keeps in
 *     device memory (sense-reversing, one arrival per block).  It is correct
 *     when every block of the grid is resident at the same time, which is
 *     what a cooperative launch guarantees and a plain launch does not;
 *     is_valid() answers true and cannot tell the two apart.
 *   - the counters belong to the device module of one translation unit, so
 *     the kernels of one file share one barrier: at most one kernel of a
 *     file that calls grid sync may be running at a time (two in flight, on
 *     two streams, would mix their arrivals and release or hang each other).
 *     A cooperative launch of one grid at a time is the use the barrier is
 *     for.
 */
#ifndef CUDA_NATIVE_CG_BASE_H_
#define CUDA_NATIVE_CG_BASE_H_

#if !defined(__cplusplus)
#error "cooperative_groups.h is C++: compile it as C++"
#else

/* The way the barrier state is declared: an inline variable where the
 * language has them, a static one (one per translation unit) where it does
 * not. */
#if __cplusplus >= 201703L
#define CN_CG_STATE_STORAGE inline __device__
#else
#define CN_CG_STATE_STORAGE static __device__
#endif
#define CN_CG_QUALIFIER __forceinline__ __device__

namespace cooperative_groups {

namespace cn_detail {

/* The number of threads of a warp, the unit the tiles and the coalesced
 * groups are cut from. */
static constexpr unsigned int kWarpSize = 32u;
/* The mask of every lane of a warp. */
static constexpr unsigned int kFullMask = 0xffffffffu;

/* What a thread_group is: one value for each kind of group. */
enum group_kind : unsigned int {
	kind_invalid = 0,
	kind_grid = 1,
	kind_block = 2,
	kind_tile = 3,
	kind_coalesced = 4
};

/* The two counters of the grid barrier: blocks that have arrived at the
 * current barrier, and the number of barriers completed.  Zero at load. */
struct grid_barrier_state {
	unsigned int arrived;
	unsigned int generation;
};
CN_CG_STATE_STORAGE grid_barrier_state grid_barrier = {0u, 0u};

CN_CG_QUALIFIER unsigned int block_threads()
{
	return blockDim.x * blockDim.y * blockDim.z;
}

CN_CG_QUALIFIER unsigned int block_thread_rank()
{
	return (threadIdx.z * blockDim.y + threadIdx.y) * blockDim.x +
	    threadIdx.x;
}

CN_CG_QUALIFIER unsigned int grid_blocks()
{
	return gridDim.x * gridDim.y * gridDim.z;
}

CN_CG_QUALIFIER unsigned int grid_block_rank()
{
	return (blockIdx.z * gridDim.y + blockIdx.y) * gridDim.x + blockIdx.x;
}

/* The lane of the calling thread in its warp.  Time: O(1). */
CN_CG_QUALIFIER unsigned int lane_id()
{
	return block_thread_rank() % kWarpSize;
}

/* The lanes below the calling one. */
CN_CG_QUALIFIER unsigned int lanemask_lt()
{
	return (1u << lane_id()) - 1u;
}

/* Wait until every thread of every block of the grid has reached this call.
 * One thread of each block takes part in the barrier; the block barriers
 * before and after it keep the others behind it.  The last block to arrive
 * resets the arrival count and then opens the barrier by advancing the
 * generation; the others spin on the generation they read before arriving.
 * Time: O(blocks) atomic operations on one word.  Space: O(1). */
CN_CG_QUALIFIER void grid_sync()
{
	__syncthreads();
	if ((threadIdx.x | threadIdx.y | threadIdx.z) == 0u) {
		volatile unsigned int *generation = &grid_barrier.generation;
		const unsigned int seen = *generation;

		__threadfence();
		if (atomicAdd(&grid_barrier.arrived, 1u) ==
		    grid_blocks() - 1u) {
			atomicAdd(&grid_barrier.arrived, 0u - grid_blocks());
			__threadfence();
			atomicAdd(&grid_barrier.generation, 1u);
		} else {
			while (*generation == seen) {
			}
		}
		__threadfence();
	}
	__syncthreads();
}

} /* namespace cn_detail */

/* thread_group: any group, its kind and size kept as data so that a tile, a
 * block or a grid can be passed where a group is wanted.  A derived group
 * converts to it by slicing. */
class thread_group {
protected:
	unsigned int cn_kind_;
	unsigned int cn_size_;
	unsigned int cn_mask_;	/* the lanes of a coalesced group */

	CN_CG_QUALIFIER thread_group(unsigned int kind, unsigned int size,
	    unsigned int mask)
	    : cn_kind_(kind), cn_size_(size), cn_mask_(mask)
	{
	}

public:
	CN_CG_QUALIFIER thread_group()
	    : cn_kind_(cn_detail::kind_invalid), cn_size_(0u), cn_mask_(0u)
	{
	}

	CN_CG_QUALIFIER unsigned int size() const { return cn_size_; }
	CN_CG_QUALIFIER unsigned int num_threads() const { return cn_size_; }
	CN_CG_QUALIFIER bool is_valid() const
	{
		return cn_kind_ != cn_detail::kind_invalid;
	}

	/* The rank of the calling thread in the group, 0 to size() - 1. */
	CN_CG_QUALIFIER unsigned int thread_rank() const
	{
		switch (cn_kind_) {
		case cn_detail::kind_grid:
			return cn_detail::grid_block_rank() *
			    cn_detail::block_threads() +
			    cn_detail::block_thread_rank();
		case cn_detail::kind_block:
			return cn_detail::block_thread_rank();
		case cn_detail::kind_tile:
			return cn_detail::block_thread_rank() % cn_size_;
		case cn_detail::kind_coalesced:
			return __popc(cn_mask_ & cn_detail::lanemask_lt());
		default:
			return 0u;
		}
	}

	/* Wait for every thread of the group. */
	CN_CG_QUALIFIER void sync() const
	{
		switch (cn_kind_) {
		case cn_detail::kind_grid:
			cn_detail::grid_sync();
			break;
		case cn_detail::kind_block:
			__syncthreads();
			break;
		case cn_detail::kind_tile:
			__syncwarp();
			break;
		case cn_detail::kind_coalesced:
			__syncwarp(cn_mask_);
			break;
		default:
			break;
		}
	}
};

/* thread_block: the threads of the block of the calling thread. */
class thread_block : public thread_group {
public:
	/* Use this_thread_block(). */
	CN_CG_QUALIFIER thread_block()
	    : thread_group(cn_detail::kind_block, cn_detail::block_threads(),
	    0u)
	{
	}

	CN_CG_QUALIFIER void sync() const { __syncthreads(); }
	CN_CG_QUALIFIER unsigned int thread_rank() const
	{
		return cn_detail::block_thread_rank();
	}
	CN_CG_QUALIFIER unsigned int size() const
	{
		return cn_detail::block_threads();
	}
	CN_CG_QUALIFIER unsigned int num_threads() const { return size(); }
	CN_CG_QUALIFIER dim3 group_index() const { return blockIdx; }
	CN_CG_QUALIFIER dim3 thread_index() const { return threadIdx; }
	CN_CG_QUALIFIER dim3 dim_threads() const { return blockDim; }
};

CN_CG_QUALIFIER thread_block this_thread_block()
{
	return thread_block();
}

/* grid_group: every thread of the grid.  sync() needs every block resident
 * (see the top of this file). */
class grid_group : public thread_group {
public:
	/* Use this_grid(). */
	CN_CG_QUALIFIER grid_group()
	    : thread_group(cn_detail::kind_grid,
	    cn_detail::grid_blocks() * cn_detail::block_threads(), 0u)
	{
	}

	CN_CG_QUALIFIER void sync() const { cn_detail::grid_sync(); }
	CN_CG_QUALIFIER bool is_valid() const { return true; }
	CN_CG_QUALIFIER unsigned long long size() const
	{
		return (unsigned long long)cn_detail::grid_blocks() *
		    cn_detail::block_threads();
	}
	CN_CG_QUALIFIER unsigned long long num_threads() const
	{
		return size();
	}
	CN_CG_QUALIFIER unsigned long long thread_rank() const
	{
		return (unsigned long long)cn_detail::grid_block_rank() *
		    cn_detail::block_threads() + cn_detail::block_thread_rank();
	}
	CN_CG_QUALIFIER unsigned long long block_rank() const
	{
		return cn_detail::grid_block_rank();
	}
	CN_CG_QUALIFIER unsigned long long num_blocks() const
	{
		return cn_detail::grid_blocks();
	}
	CN_CG_QUALIFIER dim3 dim_blocks() const { return gridDim; }
	CN_CG_QUALIFIER dim3 block_index() const { return blockIdx; }
	CN_CG_QUALIFIER dim3 dim_threads() const { return blockDim; }
	CN_CG_QUALIFIER dim3 thread_index() const { return threadIdx; }
};

CN_CG_QUALIFIER grid_group this_grid()
{
	return grid_group();
}

/* Wait for every thread of the group; the two spellings of the API. */
template <typename Group>
CN_CG_QUALIFIER void sync(const Group &group)
{
	group.sync();
}

template <typename Group>
CN_CG_QUALIFIER void wait(const Group &group)
{
	group.sync();
}

} /* namespace cooperative_groups */

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_CG_BASE_H_ */
