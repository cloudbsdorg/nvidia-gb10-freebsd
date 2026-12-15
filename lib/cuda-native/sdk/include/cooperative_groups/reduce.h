/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cooperative_groups/reduce.h> - cuda-native SDK (Track #2433).  The
 * reduce() collective of the Cooperative Groups API and its operators, for a
 * thread_block_tile and a coalesced_group.  Every thread of the group gets the
 * result.  The operands are combined in an order the API leaves open, so an
 * operator that is not associative (a floating point sum) may differ from the
 * reference implementation in its last bits.
 */
#ifndef _COOPERATIVE_GROUPS_REDUCE_H_
#define _COOPERATIVE_GROUPS_REDUCE_H_

#if !defined(__cplusplus)
#error "cooperative_groups/reduce.h is C++: compile it as C++"
#else

#include "cooperative_groups.h"

namespace cooperative_groups {

template <typename T>
struct plus {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return a + b;
	}
};

template <typename T>
struct less {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return b < a ? b : a;
	}
};

template <typename T>
struct greater {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return a < b ? b : a;
	}
};

template <typename T>
struct bit_and {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return a & b;
	}
};

template <typename T>
struct bit_or {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return a | b;
	}
};

template <typename T>
struct bit_xor {
	CN_CG_QUALIFIER T operator()(const T &a, const T &b) const
	{
		return a ^ b;
	}
};

namespace cn_detail {
template <typename T>
struct remove_reference {
	typedef T type;
};
template <typename T>
struct remove_reference<T &> {
	typedef T type;
};
template <typename T>
struct remove_reference<T &&> {
	typedef T type;
};
template <typename T>
struct remove_const {
	typedef T type;
};
template <typename T>
struct remove_const<const T> {
	typedef T type;
};
/* The type a reduction works in: the argument's, without reference or const. */
template <typename Arg>
struct value_type {
	typedef typename remove_const<
	    typename remove_reference<Arg>::type>::type type;
};
} /* namespace cn_detail */

/* The reduction of VALUE over the threads of a tile: the butterfly of
 * exchanges at distance Size / 2 down to 1, log2(Size) steps. */
template <typename Arg, typename Op, unsigned int Size, typename Parent>
CN_CG_QUALIFIER typename cn_detail::value_type<Arg>::type
reduce(const thread_block_tile<Size, Parent> &group, Arg &&value, Op &&op)
{
	typename cn_detail::value_type<Arg>::type result = value;

	for (unsigned int offset = Size / 2u; offset != 0u; offset /= 2u)
		result = op(result, group.shfl_xor(result, offset));
	return result;
}

/* The reduction of VALUE over a coalesced group: a tree on the ranks, the
 * total gathered at rank 0 and handed to every thread. */
template <typename Arg, typename Op>
CN_CG_QUALIFIER typename cn_detail::value_type<Arg>::type
reduce(const coalesced_group &group, Arg &&value, Op &&op)
{
	typename cn_detail::value_type<Arg>::type result = value;
	const unsigned int rank = group.thread_rank();
	const unsigned int count = group.size();

	for (unsigned int step = 1u; step < count; step *= 2u) {
		const typename cn_detail::value_type<Arg>::type other =
		    group.shfl(result, rank + step < count ? rank + step : rank);

		if (rank % (2u * step) == 0u && rank + step < count)
			result = op(result, other);
	}
	return group.shfl(result, 0u);
}

} /* namespace cooperative_groups */

#endif /* __cplusplus */

#endif /* _COOPERATIVE_GROUPS_REDUCE_H_ */
