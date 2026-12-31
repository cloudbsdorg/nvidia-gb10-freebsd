/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chip_fixture.h - a made-up chip for the registry test: no real chip, class
 * number or architecture is in it.  The values are far from any the RM names.
 */
#ifndef _CHIP_FIXTURE_H_
#define _CHIP_FIXTURE_H_

#include "nvrm_chip.h"
#include "nvrm_cs.h"

/* The made-up architecture and its two implementations. */
#define FX_ARCH			0xf00
#define FX_IMPL_PLAIN		0x01
#define FX_IMPL_WIDE		0x02
/* The classes of the made-up family: the key pair and one per channel slot. */
#define FX_CLS_GPFIFO		0xf06f
#define FX_CLS_COMPUTE		0xf0c0
#define FX_CLS_3D		0xf097
#define FX_CLS_COPY		0xf0b5
#define FX_CLS_USERMODE		0xf061
#define FX_COMPUTE_MAJOR	99
#define FX_COMPUTE_MINOR	9
#define FX_FAMILY_NAME		"FX10x"
/* A second made-up chip, registered after the first: its classes for the compute
 * slot are another, and the device that lists both gets this one's (the newest
 * chip is asked first). */
#define FX2_CLS_GPFIFO		0xf16f
#define FX2_CLS_COMPUTE		0xf1c0
#define FX2_CLS_COPY		0xf1b5
#define FX2_CLS_USERMODE	0xf161
#define FX2_ARCH		0xf10

extern const nvrm_chip fixture_chip;
/* A made-up chip that names the architecture of the first one again. */
extern const nvrm_chip fixture_chip_same_arch;
/* A made-up chip with a number of family rows, to fill the registry. */
extern const nvrm_chip fixture_chip_many_rows;
/* A made-up chip with nothing in it. */
extern const nvrm_chip fixture_chip_empty;
/* The second made-up chip, and a chip whose chipset group is empty but names
 * the architecture of the first. */
extern const nvrm_chip fixture_chip_second;
extern const nvrm_chip fixture_chip_empty_group;
/* A chip that declares more family rows than a count can hold: refused. */
extern const nvrm_chip fixture_chip_huge_count;
#define FX_MANY_ROWS		NVRM_CHIP_FAMILIES_MAX
/* Fill the rows of fixture_chip_many_rows and fixture_chip_huge_count. */
void fixture_chip_many_rows_build(void);

#endif /* _CHIP_FIXTURE_H_ */
