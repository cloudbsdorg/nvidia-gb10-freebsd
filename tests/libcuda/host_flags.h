/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_flags.h - what the tests of the flags of pinned host memory share (the
 * driver test and the runtime test): the size and offsets they use, and the
 * flag values that are none of the three flags of cuMemHostAlloc and
 * cudaHostAlloc.
 */
#ifndef LIBCUDA_TEST_HOST_FLAGS_H_
#define LIBCUDA_TEST_HOST_FLAGS_H_

enum { HF_AREA_BYTES = 4096, HF_OFFSET = 100, HF_PATTERN = 0x5a };

/* Every bit that is none of the three, alone and with them. */
static const unsigned int hf_bad_flags[] = {
	0x08, 0x10, 0x80, 0x10000, 0x80000000U, 0xfffffff8U, 0xffffffffU,
	0x08 | 0x01, 0x10 | 0x02, 0x20 | 0x07
};

#endif
