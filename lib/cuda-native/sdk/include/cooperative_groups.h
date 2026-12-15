/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cooperative_groups.h> - cuda-native SDK (Track #2433).  The Cooperative
 * Groups API of the CUDA Programming Guide, as far as ggml-cuda, PyTorch and
 * the CUDA samples use it:
 *
 *   this_thread_block()   thread_block        sync, rank, size, indices
 *   this_grid()           grid_group          sync (every block resident)
 *   tiled_partition<N>()  thread_block_tile   rank, size, shfl*, any, all, ballot
 *   coalesced_threads()   coalesced_group     rank, size, shfl*, any, all, ballot
 *   sync(group), wait(group)
 *
 * and, in <cooperative_groups/reduce.h>, reduce() with the plus, less,
 * greater, bit_and, bit_or and bit_xor operators.  The parts are under
 * cuda_native/cg/: base.h holds the groups and the grid barrier, tile.h the
 * partitions.  Not provided: labeled_partition, binary_partition,
 * memcpy_async, wait_prior, the scan and invoke_one helpers, cluster_group
 * and multi_grid_group; each is a compile error, not a wrong answer.
 */
#ifndef _COOPERATIVE_GROUPS_H_
#define _COOPERATIVE_GROUPS_H_

#if !defined(__cplusplus)
#error "cooperative_groups.h is C++: compile it as C++"
#else

#include "cuda_native/cg/base.h"
#include "cuda_native/cg/tile.h"

#endif /* __cplusplus */

#endif /* _COOPERATIVE_GROUPS_H_ */
