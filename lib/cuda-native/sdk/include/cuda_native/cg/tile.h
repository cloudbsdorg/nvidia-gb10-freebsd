/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_native/cg/tile.h - cuda-native SDK (Track #2433): the partitions of the
 * Cooperative Groups API: thread_block_tile<Size> and tiled_partition, and
 * coalesced_group and coalesced_threads.  Written from the public Cooperative
 * Groups chapter of the CUDA Programming Guide; <cooperative_groups.h> is the
 * header to include.
 *
 * Tiles are at most a warp (Size 1, 2, 4, 8, 16 or 32), and every thread of
 * the warp must reach a tile operation together, as the Programming Guide
 * says; the collectives therefore name the whole warp and pick the tile's
 * lanes out of the answer.  labeled_partition, binary_partition and
 * memcpy_async are not provided.
 */
#ifndef CUDA_NATIVE_CG_TILE_H_
#define CUDA_NATIVE_CG_TILE_H_

#include "cuda_native/cg/base.h"

#if defined(__cplusplus)

namespace cooperative_groups {

namespace cn_detail {

/* Move a value of any trivially copyable type through a 32-bit shuffle: the
 * value is cut in words, each word is shuffled by OP, and the words are put
 * back together.  Time: O(sizeof(T) / 4) shuffles. */
template <typename T, typename Op>
CN_CG_QUALIFIER T shuffle_words(const T &value, Op op)
{
	static constexpr unsigned int kWords = (sizeof(T) + 3u) / 4u;
	unsigned int words[kWords];
	T result;

	words[kWords - 1u] = 0u;
	__builtin_memcpy(words, &value, sizeof(T));
	for (unsigned int i = 0; i < kWords; i++)
		words[i] = op(words[i]);
	__builtin_memcpy(&result, words, sizeof(T));
	return result;
}

/* The low bits of a warp mask that a tile of SIZE lanes takes (SIZE from 1
 * to 32). */
CN_CG_QUALIFIER unsigned int tile_bits(unsigned int size)
{
	return kFullMask >> (kWarpSize - size);
}

/* The four warp shuffles on one 32-bit word, over the whole warp, with the
 * segment WIDTH a tile cuts the warp into. */
struct shuffle_idx {
	static CN_CG_QUALIFIER unsigned int apply(unsigned int word, int arg,
	    int width)
	{
		return (unsigned int)__shfl_sync(kFullMask, (int)word, arg, width);
	}
};
struct shuffle_up {
	static CN_CG_QUALIFIER unsigned int apply(unsigned int word, int arg,
	    int width)
	{
		return (unsigned int)__shfl_up_sync(kFullMask, (int)word,
		    (unsigned int)arg, width);
	}
};
struct shuffle_down {
	static CN_CG_QUALIFIER unsigned int apply(unsigned int word, int arg,
	    int width)
	{
		return (unsigned int)__shfl_down_sync(kFullMask, (int)word,
		    (unsigned int)arg, width);
	}
};
struct shuffle_xor {
	static CN_CG_QUALIFIER unsigned int apply(unsigned int word, int arg,
	    int width)
	{
		return (unsigned int)__shfl_xor_sync(kFullMask, (int)word, arg,
		    width);
	}
};

/* Shuffle a value of any trivially copyable type by KIND with ARG. */
template <typename Kind, typename T>
CN_CG_QUALIFIER T shuffle(const T &value, int arg, int width)
{
	return shuffle_words(value, [=](unsigned int word) {
		return Kind::apply(word, arg, width);
	});
}

/* The lane that holds the RANK-th set bit of MASK (rank from 0); 32 when the
 * mask has fewer bits.  Time: O(rank). */
CN_CG_QUALIFIER unsigned int lane_of_rank(unsigned int mask,
    unsigned int rank)
{
	unsigned int lane = 0;

	for (; lane < kWarpSize; lane++) {
		if ((mask >> lane) & 1u) {
			if (rank == 0u)
				break;
			rank--;
		}
	}
	return lane;
}

/* The size of the thread group a tile is cut from, for the meta-group
 * queries: a block's threads, or a tile's size. */
template <typename Parent>
struct parent_size {
	static CN_CG_QUALIFIER unsigned int get() { return block_threads(); }
};

/* A tile whose size is a run-time value, as a thread_group. */
class dynamic_tile : public thread_group {
public:
	CN_CG_QUALIFIER explicit dynamic_tile(unsigned int size)
	    : thread_group(kind_tile, size, 0u)
	{
	}
};

} /* namespace cn_detail */

template <unsigned int Size, typename Parent>
class thread_block_tile;

namespace cn_detail {
template <unsigned int Size, typename Parent>
struct parent_size<thread_block_tile<Size, Parent> > {
	static CN_CG_QUALIFIER unsigned int get() { return Size; }
};
} /* namespace cn_detail */

/* thread_block_tile<Size, Parent>: Size consecutive threads of a block, cut
 * from Parent (a thread_block or another tile; void for none). */
template <unsigned int Size, typename Parent = void>
class thread_block_tile : public thread_group {
	static_assert(Size != 0u && Size <= cn_detail::kWarpSize &&
	    (Size & (Size - 1u)) == 0u,
	    "a tile has 1, 2, 4, 8, 16 or 32 threads");

public:
	/* A tile of the same size cut from another parent, as the API lets a
	 * thread_block_tile<Size> take whatever tiled_partition returns. */
	template <typename Other>
	CN_CG_QUALIFIER thread_block_tile(
	    const thread_block_tile<Size, Other> &)
	    : thread_group(cn_detail::kind_tile, Size, 0u)
	{
	}

	/* Use tiled_partition<Size>(parent). */
	CN_CG_QUALIFIER thread_block_tile()
	    : thread_group(cn_detail::kind_tile, Size, 0u)
	{
	}

	static CN_CG_QUALIFIER unsigned int size() { return Size; }
	static CN_CG_QUALIFIER unsigned int num_threads() { return Size; }
	CN_CG_QUALIFIER unsigned int thread_rank() const
	{
		return cn_detail::block_thread_rank() & (Size - 1u);
	}
	CN_CG_QUALIFIER void sync() const { __syncwarp(); }
	CN_CG_QUALIFIER unsigned int meta_group_rank() const
	{
		return (cn_detail::block_thread_rank() %
		    cn_detail::parent_size<Parent>::get()) / Size;
	}
	CN_CG_QUALIFIER unsigned int meta_group_size() const
	{
		return cn_detail::parent_size<Parent>::get() / Size;
	}

	/* Read VALUE from the thread of rank SRC (taken modulo the size of the
	 * tile), or of the rank DELTA below or above the calling one, or of
	 * the rank that differs in the bits of MASK.  A rank out of range for
	 * shfl_up, shfl_down and shfl_xor gives the calling thread's own. */
	template <typename T>
	CN_CG_QUALIFIER T shfl(T value, int src) const
	{
		return cn_detail::shuffle<cn_detail::shuffle_idx>(value, src, Size);
	}
	template <typename T>
	CN_CG_QUALIFIER T shfl_up(T value, unsigned int delta) const
	{
		return cn_detail::shuffle<cn_detail::shuffle_up>(value,
		    (int)delta, Size);
	}
	template <typename T>
	CN_CG_QUALIFIER T shfl_down(T value, unsigned int delta) const
	{
		return cn_detail::shuffle<cn_detail::shuffle_down>(value,
		    (int)delta, Size);
	}
	template <typename T>
	CN_CG_QUALIFIER T shfl_xor(T value, unsigned int mask) const
	{
		return cn_detail::shuffle<cn_detail::shuffle_xor>(value,
		    (int)mask, Size);
	}

	/* The predicate of every thread of the tile, as bits by rank. */
	CN_CG_QUALIFIER unsigned int ballot(int predicate) const
	{
		const unsigned int all = __ballot_sync(cn_detail::kFullMask,
		    predicate);

		return (all >> (cn_detail::lane_id() & ~(Size - 1u))) &
		    cn_detail::tile_bits(Size);
	}
	CN_CG_QUALIFIER int any(int predicate) const
	{
		return ballot(predicate) != 0u;
	}
	CN_CG_QUALIFIER int all(int predicate) const
	{
		return ballot(predicate) == cn_detail::tile_bits(Size);
	}
};

/* The tile of SIZE threads of a block. */
template <unsigned int Size>
CN_CG_QUALIFIER thread_block_tile<Size, thread_block>
tiled_partition(const thread_block &)
{
	return thread_block_tile<Size, thread_block>();
}

/* The tile of SIZE threads of a larger tile. */
template <unsigned int Size, unsigned int ParentSize, typename Parent>
CN_CG_QUALIFIER thread_block_tile<Size, thread_block_tile<ParentSize, Parent> >
tiled_partition(const thread_block_tile<ParentSize, Parent> &)
{
	static_assert(Size <= ParentSize, "a tile is cut from a larger one");
	return thread_block_tile<Size, thread_block_tile<ParentSize, Parent> >();
}

/* A tile whose size is known when the kernel runs.  SIZE is a power of two up
 * to 32; any other size gives an invalid group (is_valid() is false, size()
 * is 0).  The parent is not consulted: the tile is cut from the threads of the
 * block, whatever group it is given. */
CN_CG_QUALIFIER thread_group tiled_partition(const thread_group &parent,
    unsigned int size)
{
	(void)parent;
	if (size == 0u || size > cn_detail::kWarpSize || (size & (size - 1u)) != 0u)
		return thread_group();
	return cn_detail::dynamic_tile(size);
}

/* coalesced_group: the threads of the warp that are active together at the
 * call of coalesced_threads(), ranked in lane order. */
class coalesced_group : public thread_group {
public:
	/* Use coalesced_threads(). */
	CN_CG_QUALIFIER explicit coalesced_group(unsigned int mask)
	    : thread_group(cn_detail::kind_coalesced, __popc(mask), mask)
	{
	}

	CN_CG_QUALIFIER unsigned int size() const { return cn_size_; }
	CN_CG_QUALIFIER unsigned int num_threads() const { return cn_size_; }
	CN_CG_QUALIFIER unsigned int thread_rank() const
	{
		return __popc(cn_mask_ & cn_detail::lanemask_lt());
	}
	CN_CG_QUALIFIER void sync() const { __syncwarp(cn_mask_); }

	template <typename T>
	CN_CG_QUALIFIER T shfl(T value, unsigned int src) const
	{
		const unsigned int mask = cn_mask_;
		const unsigned int lane = cn_detail::lane_of_rank(mask,
		    cn_size_ == 0u ? 0u : src % cn_size_);

		return cn_detail::shuffle_words(value,
		    [=](unsigned int w) {
			return (unsigned int)__shfl_sync(mask, (int)w,
			    (int)lane);
		});
	}
	template <typename T>
	CN_CG_QUALIFIER T shfl_down(T value, unsigned int delta) const
	{
		const unsigned int rank = thread_rank();

		return shfl(value, rank + delta < cn_size_ ? rank + delta :
		    rank);
	}
	template <typename T>
	CN_CG_QUALIFIER T shfl_up(T value, unsigned int delta) const
	{
		const unsigned int rank = thread_rank();

		return shfl(value, rank >= delta ? rank - delta : rank);
	}

	/* The predicate of every thread of the group, as bits by rank. */
	CN_CG_QUALIFIER unsigned int ballot(int predicate) const
	{
		const unsigned int lanes = __ballot_sync(cn_mask_, predicate);
		unsigned int bits = 0u, rank = 0u;

		for (unsigned int lane = 0; lane < cn_detail::kWarpSize;
		    lane++) {
			if ((cn_mask_ >> lane) & 1u) {
				bits |= ((lanes >> lane) & 1u) << rank;
				rank++;
			}
		}
		return bits;
	}
	CN_CG_QUALIFIER int any(int predicate) const
	{
		return __any_sync(cn_mask_, predicate);
	}
	CN_CG_QUALIFIER int all(int predicate) const
	{
		return __all_sync(cn_mask_, predicate);
	}
};

CN_CG_QUALIFIER coalesced_group coalesced_threads()
{
	return coalesced_group(__activemask());
}

} /* namespace cooperative_groups */

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_CG_TILE_H_ */
