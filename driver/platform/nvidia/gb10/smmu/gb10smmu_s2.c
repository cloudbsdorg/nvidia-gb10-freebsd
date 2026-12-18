/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_s2.c - the stage-2 tables and the stream table entries
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

void *
alloc_tbl(size_t size)
{
	/* Naturally aligned, zeroed, below the SMMU's 40-bit output size. */
	return (contigmalloc(size, M_GB10SMMU, M_WAITOK | M_ZERO, 0,
	    (1ULL << SMMU_OAS_BITS) - 1, MAX(size, PAGE_SIZE), 0));
}

/*
 * l2_get - the second-level table for one GiB of the stage-2 address
 * space.  The IORT says which ranges are reserved; they are not always
 * the same GiB, so the tables are made as they are needed.
 */
static int
l2_get(u_int gib)
{
	if (gib >= L1_ENTRIES)
		return (EINVAL);
	if (sc.l2[gib] == NULL) {
		/*
		 * One page.  contigmalloc() can return NULL even with
		 * M_WAITOK when no contiguous page below the SMMU's output
		 * limit can be found, so the result is checked: a NULL
		 * table must not reach vtophys() or the stage-2 walk.
		 */
		sc.l2[gib] = alloc_tbl(PAGE_SIZE);
		if (sc.l2[gib] == NULL)
			return (ENOMEM);
		sc.l1[gib] = vtophys(sc.l2[gib]) | S2_TABLE;
	}
	return (0);
}

/*
 * build_s2 - the stage-2 table.
 *
 * In the trap mode the table maps the memory the IORT reserves for the
 * GPU and nothing else, so that every other access of the GPU terminates
 * and is recorded.  That means the mapping has to be exact: a block that
 * is only partly reserved must not be mapped, because the rest of it is
 * memory the firmware did not reserve for the GPU.
 *
 * The stage-2 table maps in blocks of 2 MiB, so a region the firmware
 * reserves has to be a whole number of 2 MiB blocks.  A region that is
 * not one cannot be mapped exactly, and the module refuses to attach
 * rather than map memory the firmware did not reserve.
 *
 * Every failure is reported and stops the caller: the SMMU is never
 * enabled with a table that is not the one the IORT describes.
 */
int
build_s2(void)
{
	const uint64_t blk = S2_BLOCK | S2_AF | S2_SH_IS | S2_AP_RW;
	uint64_t a, end, start, size;
	u_int i, r, gib;
	int error;

	sc.l1 = alloc_tbl(PAGE_SIZE);
	if (sc.l1 == NULL) {
		printf("gb10smmu: no memory for the stage-2 table: free "
		    "memory (or reboot) and load gb10smmu.ko again\n");
		return (ENOMEM);
	}
	if (sc.mode == MODE_IDENTITY) {
		/* 0-2 GiB is MMIO (the MSI doorbell too): device. */
		for (i = 0; i < L1_ENTRIES; i++)
			sc.l1[i] = (i * GIB) | blk |
			    (i < MMIO_GIB ? (S2_MEM_DEV | S2_XN) : S2_MEM_WB);
		return (0);
	}
	if (!sc.rmr)
		return (0);
	for (r = 0; r < (u_int)sc.nrmrs; r++) {
		start = sc.rmrs[r].base;
		size = sc.rmrs[r].length;
		if (size == 0)
			continue;
		if ((start & (MIB2 - 1)) != 0 || (size & (MIB2 - 1)) != 0) {
			printf("gb10smmu: the IORT RMR %#jx+%#jx is not a "
			    "whole number of %ju MiB blocks: it cannot be "
			    "mapped exactly, refusing to attach\n",
			    (uintmax_t)start, (uintmax_t)size,
			    (uintmax_t)(MIB2 >> 20));
			return (EINVAL);
		}
		if (start + size > (uint64_t)L1_ENTRIES * GIB) {
			printf("gb10smmu: the IORT RMR %#jx+%#jx is above the "
			    "%d GiB stage-2 table: refusing to attach\n",
			    (uintmax_t)start, (uintmax_t)size, L1_ENTRIES);
			return (EINVAL);
		}
		a = start;
		end = start + size;
		for (; a < end; ) {
			gib = (u_int)(a / GIB);
			/* The whole GiB is reserved: map it as one block. */
			if ((a & (GIB - 1)) == 0 && a + GIB <= end) {
				sc.l1[gib] = a | blk | S2_MEM_WB;
				a += GIB;
				continue;
			}
			/* Only part of it is: map the 2 MiB blocks of it. */
			error = l2_get(gib);
			if (error != 0) {
				printf("gb10smmu: no table for GiB %u: the "
				    "RMR region %#jx+%#jx cannot be mapped, "
				    "refusing to attach\n", gib,
				    (uintmax_t)start, (uintmax_t)size);
				return (error);
			}
			sc.l2[gib][(a & (GIB - 1)) / MIB2] = a | blk |
			    S2_MEM_WB;
			a += MIB2;
		}
	}
	return (0);
}

/*
 * sid_is_gpu - is this stream ID one of the GPU's?
 *
 * The GPU's own stream ID is the one the IORT gives the GPU's requester
 * ID.  In the trap mode the whole device is translated, not only the GPU
 * function: the sibling functions of the same device (the audio function
 * of a graphics card) are the GPU's DMA too, and the trap mode exists to
 * contain that DMA.  The IORT maps requester IDs to stream IDs one for
 * one, so a sibling sits the same distance from the GPU's stream ID as it
 * sits from the GPU's requester ID.
 *
 * The window is clamped on both sides to the stream-ID range the GPU's own
 * stream ID came from: a stream ID outside it belongs to another device.
 * The low end is computed in signed arithmetic, so a GPU whose stream ID is
 * below its function number gets a window that starts at the bottom of the
 * ID space instead of wrapping.
 *
 * In the identity mode only the GPU's own function is translated: the
 * stage-2 table is an identity map, and the sibling functions keep the
 * addresses they had.
 */
int
sid_is_gpu(u_long sid)
{
	int64_t hi, lo;
	uint32_t off;
	int i;

	if (sc.mode != MODE_TRAP)
		return (sid == sc.gpu_sid);
	off = sc.gpu_rid & 7;
	lo = (int64_t)sc.gpu_sid - off;
	hi = lo + 7;
	if (lo < 0)
		lo = 0;
	for (i = 0; i < sc.nsid; i++) {
		if (sc.gpu_sid < sc.sid[i].lo || sc.gpu_sid > sc.sid[i].hi)
			continue;
		if (lo < sc.sid[i].lo)
			lo = sc.sid[i].lo;
		if (hi > sc.sid[i].hi)
			hi = sc.sid[i].hi;
		break;
	}
	return (sid >= (u_long)lo && sid <= (u_long)hi);
}

void
free_tables(void)
{
	u_int i;

	free(sc.strtab, M_GB10SMMU);
	free(sc.cmdq, M_GB10SMMU);
	free(sc.evtq, M_GB10SMMU);
	free(sc.l1, M_GB10SMMU);
	sc.strtab = NULL;
	sc.cmdq = NULL;
	sc.evtq = NULL;
	sc.l1 = NULL;
	if (sc.l2 != NULL) {
		for (i = 0; i < L1_ENTRIES; i++)
			free(sc.l2[i], M_GB10SMMU);
		free(sc.l2, M_GB10SMMU);
		sc.l2 = NULL;
	}
}

/*
 * free_rmrs - the memory regions the IORT gave us, when the module does
 * not load after all.
 */
void
free_rmrs(void)
{
	free(sc.rmrs, M_GB10SMMU);
	sc.rmrs = NULL;
	sc.nrmrs = 0;
}

