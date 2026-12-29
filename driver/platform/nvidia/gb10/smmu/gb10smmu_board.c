/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_board.c - the facts of one board, and the check of the IORT against them
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

const struct gb10smmu_board_rmr gb10smmu_board_rmrs[] = {
	{ 0x300000000ULL, 0x3000000ULL },	/* iGPU _CRS range, 48 MiB */
	{ 0x280000000ULL, 0x80000000ULL },	/* 2 GiB */
	{ 0x0a1600000ULL, 0x18200000ULL },	/* WPR carveout, 386 MiB */
};
const u_int gb10smmu_board_nrmrs = nitems(gb10smmu_board_rmrs);

/*
 * cross_check - say when the IORT says something else than the values the
 * first version of this module hardcoded.  The IORT wins.
 */
void
cross_check(void)
{
	uint32_t i, r;
	int found;

	if (sc.iort_base != XCHECK_BASE)
		printf("gb10smmu: the IORT puts the SMMU at %#lx, the "
		    "hardcoded address was %#lx: using the IORT\n",
		    (u_long)sc.iort_base, XCHECK_BASE);
	/*
	 * The GPU's own stream ID against the one the first version of the
	 * module hardcoded, and the root complex's range as a diagnostic:
	 * that range holds every requester on the segment, and only the
	 * GPU's own stream is translated.
	 */
	if (sc.gpu_sid < XCHECK_SID_LO || sc.gpu_sid > XCHECK_SID_HI)
		printf("gb10smmu: the IORT gives the GPU the stream ID %#x, "
		    "the hardcoded one was %#lx-%#lx: using the IORT\n",
		    sc.gpu_sid, XCHECK_SID_LO, XCHECK_SID_HI);
	if (sc.nsid != 1 || sc.sid[0].lo != XCHECK_SID_LO ||
	    sc.sid[0].hi != XCHECK_SID_HI)
		printf("gb10smmu: the IORT root complex has %d stream-ID "
		    "range(s), the hardcoded one was %#lx-%#lx: every "
		    "requester on the segment is in it, and only the GPU's "
		    "own stream is translated\n", sc.nsid, XCHECK_SID_LO,
		    XCHECK_SID_HI);
	for (r = 0; r < gb10smmu_board_nrmrs; r++) {
		found = 0;
		for (i = 0; i < (uint32_t)sc.nrmrs; i++) {
			if (sc.rmrs[i].base == gb10smmu_board_rmrs[r].start &&
			    sc.rmrs[i].length == gb10smmu_board_rmrs[r].size) {
				found = 1;
				break;
			}
		}
		if (!found)
			printf("gb10smmu: the IORT does not reserve %#jx+%#jx "
			    "for the GPU (the hardcoded list had it)\n",
			    (uintmax_t)gb10smmu_board_rmrs[r].start,
			    (uintmax_t)gb10smmu_board_rmrs[r].size);
	}
}
