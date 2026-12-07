/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_board.h - what the first version of the module hardcoded for one board
 */
#ifndef _GB10SMMU_BOARD_H_
#define	_GB10SMMU_BOARD_H_

#include <sys/types.h>

/*
 * The facts the first version of this module hardcoded.  They are the
 * facts of one board (an ASUS Ascent GX10) and are kept only to say when
 * the IORT says something else; the module always programs what the IORT
 * says.
 */
#define	XCHECK_BASE	0x13000000UL
#define	XCHECK_SID_LO	0x000UL
#define	XCHECK_SID_HI	0x1ffUL

struct gb10smmu_board_rmr {
	uint64_t	start, size;
};
extern const struct gb10smmu_board_rmr gb10smmu_board_rmrs[];
extern const u_int gb10smmu_board_nrmrs;

/* Say when the IORT says something else than the board values. */
void cross_check(void);

#endif /* !_GB10SMMU_BOARD_H_ */
