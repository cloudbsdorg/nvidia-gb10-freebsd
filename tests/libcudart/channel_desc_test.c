/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * CUDA channel descriptors are host-side values.
 */
#include <cuda_runtime_api.h>

#include "../libcuda/t.h"

enum {
	ABSENT_CHANNEL = 0,
	BYTE_CHANNEL = 8,
	HALF_CHANNEL = 16,
	WORD_CHANNEL = 32,
	PACKED_COLOR_CHANNEL = 10,
	PACKED_ALPHA_CHANNEL = 2,
};

/* Endpoint encodings pin the public ABI of the contiguous families. */
enum {
	ABI_FLOAT = 2,
	ABI_NV12 = 4,
	ABI_UNSIGNED_NORMALIZED_END = 10,
	ABI_SIGNED_NORMALIZED_END = 16,
	ABI_BLOCK_COMPRESSED_END = 30,
	ABI_PACKED_RGBA = 31,
};

_Static_assert((int)cudaChannelFormatKindFloat == ABI_FLOAT, "float encoding");
_Static_assert((int)cudaChannelFormatKindNV12 == ABI_NV12, "NV12 encoding");
_Static_assert((int)cudaChannelFormatKindUnsignedNormalized16X4 ==
    ABI_UNSIGNED_NORMALIZED_END, "unsigned normalized encoding");
_Static_assert((int)cudaChannelFormatKindSignedNormalized16X4 ==
    ABI_SIGNED_NORMALIZED_END, "signed normalized encoding");
_Static_assert((int)cudaChannelFormatKindUnsignedBlockCompressed7SRGB ==
    ABI_BLOCK_COMPRESSED_END, "block-compressed encoding");
_Static_assert((int)cudaChannelFormatKindUnsignedNormalized1010102 ==
    ABI_PACKED_RGBA, "packed RGBA encoding");

static void
check_description(int x, int y, int z, int w, enum cudaChannelFormatKind kind)
{
	struct cudaChannelFormatDesc desc = cudaCreateChannelDesc(x, y, z, w, kind);

	CHECK_EQ(desc.x, x);
	CHECK_EQ(desc.y, y);
	CHECK_EQ(desc.z, z);
	CHECK_EQ(desc.w, w);
	CHECK_EQ(desc.f, kind);
}

int
main(void)
{
	CHECK_EQ(cudaGetDevice(NULL), cudaErrorInvalidValue);
	check_description(HALF_CHANNEL, HALF_CHANNEL, ABSENT_CHANNEL,
	    ABSENT_CHANNEL, cudaChannelFormatKindSigned);
	check_description(BYTE_CHANNEL, BYTE_CHANNEL, BYTE_CHANNEL,
	    BYTE_CHANNEL, cudaChannelFormatKindUnsigned);
	check_description(WORD_CHANNEL, ABSENT_CHANNEL, ABSENT_CHANNEL,
	    ABSENT_CHANNEL, cudaChannelFormatKindFloat);
	check_description(PACKED_COLOR_CHANNEL, PACKED_COLOR_CHANNEL,
	    PACKED_COLOR_CHANNEL, PACKED_ALPHA_CHANNEL,
	    cudaChannelFormatKindUnsignedNormalized1010102);
	check_description(ABSENT_CHANNEL, ABSENT_CHANNEL, ABSENT_CHANNEL,
	    ABSENT_CHANNEL, cudaChannelFormatKindNone);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidValue);
	return (t_done("channel descriptors"));
}
