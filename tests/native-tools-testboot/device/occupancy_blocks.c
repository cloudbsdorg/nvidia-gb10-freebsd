/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * occupancy_blocks.c - the experiment that decides the resident blocks per
 * multiprocessor of compute capability 12.x on a card: 24 (the Programming
 * Guide, Table 33, column 12.x) or 32 (the Blackwell Tuning Guide, 1.4.1.1).
 * PENDING: not run, it needs a card (GB206 or GB20B); `occupancy_blocks
 * --ptx` prints the program without one.
 *
 * What it does.  A grid of many blocks of ONE warp (32 threads), each with
 * static shared memory (1 KiB, written and read so it stays), is launched on
 * a card.  The first thread of every block reads %smid, adds one to the
 * counter of that multiprocessor, raises the maximum of that multiprocessor
 * to the new value if it is above, spins for a fixed number of iterations
 * (long enough that the blocks overlap) and takes its one off the counter.
 * The grid is 64 blocks for each multiprocessor, so the hardware always has
 * more blocks waiting than it can hold: the maximum a multiprocessor
 * reached is the most blocks it held at once.
 *
 * What to read.  The largest value of maximum[] over the multiprocessors
 * (printed, with the histogram): 24 means the Programming Guide is right,
 * 32 the Tuning Guide; any other number is a third answer (the shared
 * memory, the registers or the warps limit the run: raise nothing, read the
 * line "limited by" below).  One warp each and 1 KiB of shared memory leave
 * the warps (48) and the shared memory (100 KiB) far from limiting at 24 or
 * 32 blocks (32 x 1 KiB = 32 KiB), so the block limit is what is seen.  A
 * second run, through the launch layout of libnvrm (nvrm_compute_launch_desc
 * with max_blocks_per_mp 24 and then 32), is to be added to this row when the
 * first answer is in: it tells whether the target shared memory configuration
 * the library writes (qmd.c set_shared) changes the residency of one-warp
 * blocks.
 *
 * Usage: occupancy_blocks [--ptx]
 */
#include <cuda.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device_target.h"

enum { WARP = 32, BLOCKS_PER_SM = 64, MAX_SM = 256, SPIN = 4000000, GB20X_SM = 120,
    SHARED_BYTES = 1024 };

static const char ptx[] =
    ".version 8.8\n.target sm_120\n.address_size 64\n"
    ".visible .entry occ(.param .u64 cur, .param .u64 top, .param .u32 spin)\n{\n"
    "	.reg .b32 %r<10>;\n	.reg .b64 %rd<8>;\n	.reg .pred %p<3>;\n"
    "	.shared .align 4 .b8 pad[1024];\n"
    "	ld.param.u64 %rd1, [cur];\n	ld.param.u64 %rd2, [top];\n"
    "	ld.param.u32 %r1, [spin];\n"
    "	mov.u32 %r2, %tid.x;\n"
    "	setp.ne.u32 %p1, %r2, 0;\n	@%p1 bra done;\n"
    "	mov.u32 %r3, %smid;\n	mul.wide.u32 %rd3, %r3, 4;\n"
    "	add.u64 %rd4, %rd1, %rd3;\n	add.u64 %rd5, %rd2, %rd3;\n"
    "	atom.global.add.u32 %r4, [%rd4], 1;\n	add.u32 %r4, %r4, 1;\n"
    "	atom.global.max.u32 %r5, [%rd5], %r4;\n"
    "	mov.u32 %r6, 0;\nloop:\n	add.u32 %r6, %r6, 1;\n"
    "	setp.lt.u32 %p2, %r6, %r1;\n	@%p2 bra loop;\n"
    "	atom.global.add.u32 %r7, [%rd4], 0xffffffff;\n"
    "done:\n	ret;\n}\n";

#define CHECK(call) do { \
	CUresult e_ = (call); \
	if (e_ != CUDA_SUCCESS) { \
		const char *n_ = "unknown"; \
		cuGetErrorName(e_, &n_); \
		printf("%s: %s\n", #call, n_); \
		return (1); \
	} \
} while (0)

int
main(int argc, char **argv)
{
	CUdevice dev;
	CUcontext ctx;
	CUmodule mod;
	CUfunction fn;
	CUdeviceptr cur, top;
	uint32_t maxv[MAX_SM] = { 0 }, spin = SPIN, best = 0;
	int sms, i, histogram[WARP + 1] = { 0 };
	unsigned blocks;
	void *args[3];

	if (argc > 1 && strcmp(argv[1], "--ptx") == 0) {
		fputs(ptx, stdout);
		return (0);
	}
	device_requires("occupancy_blocks", GB20X_SM, "the resident blocks per multiprocessor of compute capability 12.x are the question it asks");
	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&dev, 0));
	CHECK(cuCtxCreate(&ctx, 0, dev));
	CHECK(cuDeviceGetAttribute(&sms, CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, dev));
	if (sms > MAX_SM)
		sms = MAX_SM;
	{
		char target[DEVICE_TARGET_TEXT];
		const char *loaded = device_ptx_text(ptx, target, sizeof(target));

		if (loaded == NULL)
			return (1);
		CHECK(cuModuleLoadData(&mod, loaded));
	}
	CHECK(cuModuleGetFunction(&fn, mod, "occ"));
	CHECK(cuMemAlloc(&cur, MAX_SM * sizeof(uint32_t)));
	CHECK(cuMemAlloc(&top, MAX_SM * sizeof(uint32_t)));
	CHECK(cuMemsetD32(cur, 0, MAX_SM));
	CHECK(cuMemsetD32(top, 0, MAX_SM));
	args[0] = &cur;
	args[1] = &top;
	args[2] = &spin;
	blocks = (unsigned)sms * BLOCKS_PER_SM;
	CHECK(cuLaunchKernel(fn, blocks, 1, 1, WARP, 1, 1, 0, 0, args, NULL));
	CHECK(cuCtxSynchronize());
	CHECK(cuMemcpyDtoH(maxv, top, sizeof(maxv)));
	for (i = 0; i < sms; i++) {
		if (maxv[i] > best)
			best = maxv[i];
		if (maxv[i] <= WARP)
			histogram[maxv[i]]++;
	}
	printf("multiprocessors %d, blocks %u of one warp, %d bytes of shared memory\n",
	    sms, blocks, SHARED_BYTES);
	printf("the most blocks one multiprocessor held at once: %u\n", best);
	for (i = 0; i <= WARP; i++)
		if (histogram[i] != 0)
			printf("  %d multiprocessors reached %d\n", histogram[i], i);
	printf("answer: %s\n", best == 24 ? "24 (Programming Guide)" :
	    best == 32 ? "32 (Tuning Guide)" : "another number: see limited by");
	printf("limited by: warps %d, shared memory %d KiB, blocks %u\n",
	    48, 100, best);
	return (0);
}
