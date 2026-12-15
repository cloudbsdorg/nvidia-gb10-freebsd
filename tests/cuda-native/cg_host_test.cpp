// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cg_host_test.cpp - test of the arithmetic of <cooperative_groups.h> (Track
// #2433): the headers' own code, run for one thread on the host through
// cg_host_shim.h.  Ranks, sizes and validity of the groups, the lanes a
// coalesced group maps ranks to, the masks of a tile's ballot, the operators
// of reduce() and the steps of its butterfly, and the grid barrier's counters.
// Every check prints ok or FAIL; the exit status is the number of failures.

#include <cstdio>

#include "cg_host_shim.h"
#include "cooperative_groups.h"
#include "cooperative_groups/reduce.h"

namespace cg = cooperative_groups;

static int failures;

static void
check(bool condition, const char *what)
{
	if (condition) {
		std::printf("ok   %s\n", what);
	} else {
		std::printf("FAIL %s\n", what);
		failures++;
	}
}

// The thread at linear index TID of a block of 64.
static void
set_thread(unsigned int tid)
{
	threadIdx = {tid, 0, 0};
	blockDim = {64, 1, 1};
	blockIdx = {0, 0, 0};
	gridDim = {1, 1, 1};
}

static void
test_block_and_dynamic_tiles()
{
	bool good = true;

	for (unsigned int tid = 0; tid < 64; tid++) {
		set_thread(tid);
		const cg::thread_block block = cg::this_thread_block();
		const cg::thread_group dyn = cg::tiled_partition(block, 16);
		const cg::thread_block_tile<8, cg::thread_block> eight =
		    cg::tiled_partition<8>(block);

		good = good && block.thread_rank() == tid && block.size() == 64 &&
		    dyn.is_valid() && dyn.size() == 16 && dyn.thread_rank() == tid % 16 &&
		    eight.thread_rank() == tid % 8 && eight.meta_group_rank() == tid / 8 &&
		    eight.meta_group_size() == 8;
	}
	check(good, "a block of 64: ranks, sizes, a tile of 16 and a tile of 8 with its meta group");
	set_thread(5);
	const cg::thread_block block = cg::this_thread_block();
	check(!cg::tiled_partition(block, 0).is_valid() && cg::tiled_partition(block, 0).size() == 0,
	    "a dynamic tile of 0 is an invalid group");
	check(!cg::tiled_partition(block, 3).is_valid(), "a dynamic tile of 3 is an invalid group");
	check(!cg::tiled_partition(block, 48).is_valid(), "a dynamic tile of 48 is an invalid group");
	check(!cg::tiled_partition(block, 64).is_valid(), "a dynamic tile of 64 is an invalid group");
	check(cg::tiled_partition(block, 32).is_valid() && cg::tiled_partition(block, 1).is_valid(),
	    "dynamic tiles of 32 and of 1 are valid");
	check(cg::thread_group().size() == 0 && !cg::thread_group().is_valid() &&
	    cg::thread_group().thread_rank() == 0, "a default group is invalid, of size 0 and rank 0");
}

static void
test_grid()
{
	set_thread(9);
	gridDim = {4, 1, 1};
	blockIdx = {3, 0, 0};
	const cg::grid_group grid = cg::this_grid();

	check(grid.size() == 256 && grid.num_blocks() == 4 && grid.block_rank() == 3 &&
	    grid.thread_rank() == 3 * 64 + 9, "a grid of 4 blocks of 64: size, blocks, block rank and thread rank");
	set_thread(0);
	cg::this_grid().sync();
	cg::this_grid().sync();
	check(cg::cn_detail::grid_barrier.generation == 2 && cg::cn_detail::grid_barrier.arrived == 0,
	    "two barriers of a one-block grid advance the generation twice and leave no arrival");
}

static void
test_coalesced()
{
	// Active lanes 1, 3, 4, 6 (mask 0x5a): ranks 0..3.
	shim_active_mask = 0x5au;
	bool good = true;
	const unsigned int lanes[] = {1, 3, 4, 6};

	for (unsigned int r = 0; r < 4; r++) {
		set_thread(lanes[r]);
		const cg::coalesced_group g = cg::coalesced_threads();

		good = good && g.size() == 4 && g.thread_rank() == r;
	}
	check(good, "a coalesced group of the lanes 1, 3, 4 and 6: size 4 and ranks 0 to 3 in lane order");
	set_thread(4);
	const cg::coalesced_group g = cg::coalesced_threads();

	g.shfl(7, 2);
	check(shim_last_src_lane == 4, "shfl(2) reads the lane of rank 2");
	g.shfl(7, 0);
	check(shim_last_src_lane == 1, "shfl(0) reads the lane of rank 0");
	g.shfl(7, 4);
	check(shim_last_src_lane == 1, "shfl(4) wraps to rank 0, a lane inside the mask");
	g.shfl(7, 7);
	check(shim_last_src_lane == 6, "shfl(7) wraps to rank 3");
	shim_ballot_result = 0x48u;	// lanes 3 and 6
	check(g.ballot(1) == 0xau, "ballot gives the predicate by rank: lanes 3 and 6 are ranks 1 and 3 (0xa)");
	shim_active_mask = 0xffffffffu;
}

static void
test_tile_ballot()
{
	set_thread(10);
	const cg::thread_block_tile<8, cg::thread_block> tile =
	    cg::tiled_partition<8>(cg::this_thread_block());

	shim_ballot_result = 0x00ab0f00u;	// the tile of lanes 8 to 15 holds 0x0f
	check(tile.ballot(1) == 0x0fu, "a tile of 8 at lanes 8 to 15 takes bits 8 to 15 of the vote");
	check(tile.any(1) == 1, "any: a nonzero vote of the tile");
	shim_ballot_result = 0x0000ff00u;
	check(tile.all(1) == 1, "all: every bit of the tile is set");
	shim_ballot_result = 0x0000fe00u;
	check(tile.all(1) == 0, "all: one bit of the tile is clear");
	shim_ballot_result = 0xffff00ffu;
	check(tile.any(1) == 0, "any: the other tiles' bits do not count");
}

static void
test_reduce()
{
	set_thread(3);
	const cg::thread_block_tile<4, cg::thread_block> tile =
	    cg::tiled_partition<4>(cg::this_thread_block());

	check(cg::less<int>()(3, 5) == 3 && cg::less<int>()(5, 3) == 3, "less is the minimum");
	check(cg::greater<int>()(3, 5) == 5 && cg::greater<int>()(5, 3) == 5, "greater is the maximum");
	check(cg::plus<int>()(3, 5) == 8 && cg::bit_and<int>()(6, 3) == 2 && cg::bit_or<int>()(6, 3) == 7 &&
	    cg::bit_xor<int>()(6, 3) == 5, "plus, bit_and, bit_or and bit_xor");
	// The shuffles return their own operand: a sum doubles at each of the two steps of a tile of 4.
	shim_xor_count = 0;
	check(cg::reduce(tile, 5, cg::plus<int>()) == 20, "a reduction of a tile of 4 takes two steps");
	check(shim_xor_count == 2 && shim_xor_log[0] == 2 && shim_xor_log[1] == 1,
	    "the butterfly of a tile of 4 exchanges at distances 2 and 1");
	check(cg::reduce(tile, 5, cg::less<int>()) == 5 && cg::reduce(tile, 5, cg::greater<int>()) == 5,
	    "a minimum and a maximum of equal operands");
}

int
main()
{
	test_block_and_dynamic_tiles();
	test_grid();
	test_coalesced();
	test_tile_ballot();
	test_reduce();
	return failures;
}
