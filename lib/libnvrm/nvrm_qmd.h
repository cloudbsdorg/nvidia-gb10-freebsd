/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_qmd.h - the queue meta data (QMD) of a compute launch, version 5.0:
 * the layout the Blackwell compute classes (BLACKWELL_COMPUTE_A 0xCDC0 and
 * BLACKWELL_COMPUTE_B 0xCEC0) read.  Not installed.
 *
 * The bit positions are the fields of NVIDIA's QMDV05_00 layout (the MW(hi:lo)
 * lines of clcec0qmd.h and clcdc0qmd.h, MIT-licensed, as carried by the Mesa
 * tree; the open-gpu-kernel-modules tree has the same layout in
 * cla0c0qmd.h's later versions).  A QMD is 96 dwords (384 bytes) that the GPU
 * fetches from memory at a 256-byte aligned address; a field is a bit range
 * of that little-endian bit string.  The set and get functions here are the
 * only code that knows a field's place: the launch path writes with
 * nvrm_qmd_set() and the fake backend reads with nvrm_qmd_get().
 */
#ifndef _NVRM_QMD_H_
#define _NVRM_QMD_H_

#include <stddef.h>
#include <stdint.h>

#include "nvrm_cs.h"

#define NVRM_QMD_BYTES		384
_Static_assert(NVRM_QMD_BYTES <= NVRM_CS_QMD_MAX_BYTES, "the QMD must fit the core's buffer");
#define NVRM_QMD_DWORDS		(NVRM_QMD_BYTES / 4)
#define NVRM_QMD_ALIGN		256
_Static_assert(NVRM_QMD_ALIGN == NVRM_CS_QMD_ALIGN, "the QMD alignment is the core's");
#define NVRM_QMD_CBUFS		8	/* constant buffer slots in a QMD */
#define NVRM_QMD_CBUF_UNIT_BYTES	16	/* the unit of a cbuf size field */

/* A field: its low and its high bit (inclusive), as MW(hi:lo) names them. */
typedef struct nvrm_qmd_field {
	unsigned	lo, hi;
	const char	*name;
} nvrm_qmd_field;

/* Header of the QMD. */
#define NVRM_QMD_F_DEPENDENCE_COUNTER	((nvrm_qmd_field){ 128, 143, "DEPENDENCE_COUNTER" })
#define NVRM_QMD_F_QMD_GROUP_ID		((nvrm_qmd_field){ 144, 149, "QMD_GROUP_ID" })
#define NVRM_QMD_F_QMD_TYPE		((nvrm_qmd_field){ 151, 153, "QMD_TYPE" })
#define NVRM_QMD_F_API_VISIBLE_CALL_LIMIT ((nvrm_qmd_field){ 456, 456, "API_VISIBLE_CALL_LIMIT" })
#define NVRM_QMD_F_SAMPLER_INDEX	((nvrm_qmd_field){ 457, 457, "SAMPLER_INDEX" })
#define NVRM_QMD_F_MINOR_VERSION	((nvrm_qmd_field){ 464, 467, "QMD_MINOR_VERSION" })
#define NVRM_QMD_F_MAJOR_VERSION	((nvrm_qmd_field){ 468, 471, "QMD_MAJOR_VERSION" })
/* The program. */
#define NVRM_QMD_F_PROGRAM_ADDRESS_LOWER ((nvrm_qmd_field){ 1024, 1055, "PROGRAM_ADDRESS_LOWER_SHIFTED4" })
#define NVRM_QMD_F_PROGRAM_ADDRESS_UPPER ((nvrm_qmd_field){ 1056, 1076, "PROGRAM_ADDRESS_UPPER_SHIFTED4" })
#define NVRM_QMD_F_THREADS_X		((nvrm_qmd_field){ 1088, 1103, "CTA_THREAD_DIMENSION0" })
#define NVRM_QMD_F_THREADS_Y		((nvrm_qmd_field){ 1104, 1119, "CTA_THREAD_DIMENSION1" })
#define NVRM_QMD_F_THREADS_Z		((nvrm_qmd_field){ 1120, 1127, "CTA_THREAD_DIMENSION2" })
#define NVRM_QMD_F_REGISTER_COUNT	((nvrm_qmd_field){ 1128, 1136, "REGISTER_COUNT" })
#define NVRM_QMD_F_BARRIER_COUNT	((nvrm_qmd_field){ 1137, 1141, "BARRIER_COUNT" })
#define NVRM_QMD_F_SHARED_SIZE		((nvrm_qmd_field){ 1152, 1162, "SHARED_MEMORY_SIZE_SHIFTED7" })
#define NVRM_QMD_F_MIN_SM_CONFIG	((nvrm_qmd_field){ 1163, 1168, "MIN_SM_CONFIG_SHARED_MEM_SIZE" })
#define NVRM_QMD_F_MAX_SM_CONFIG	((nvrm_qmd_field){ 1169, 1174, "MAX_SM_CONFIG_SHARED_MEM_SIZE" })
#define NVRM_QMD_F_TARGET_SM_CONFIG	((nvrm_qmd_field){ 1175, 1180, "TARGET_SM_CONFIG_SHARED_MEM_SIZE" })
#define NVRM_QMD_F_LOCAL_LOW		((nvrm_qmd_field){ 1184, 1199, "SHADER_LOCAL_MEMORY_LOW_SIZE_SHIFTED4" })
#define NVRM_QMD_F_LOCAL_HIGH		((nvrm_qmd_field){ 1200, 1215, "SHADER_LOCAL_MEMORY_HIGH_SIZE_SHIFTED4" })
#define NVRM_QMD_F_GRID_WIDTH		((nvrm_qmd_field){ 1248, 1279, "GRID_WIDTH" })
#define NVRM_QMD_F_GRID_HEIGHT		((nvrm_qmd_field){ 1280, 1295, "GRID_HEIGHT" })
#define NVRM_QMD_F_GRID_DEPTH		((nvrm_qmd_field){ 1312, 1327, "GRID_DEPTH" })

/* The fields of constant buffer i (0 .. NVRM_QMD_CBUFS - 1). */
#define NVRM_QMD_CBUF_ADDR_LOWER(i) \
	((nvrm_qmd_field){ 1344 + (i) * 64, 1375 + (i) * 64, \
	    "CONSTANT_BUFFER_ADDR_LOWER_SHIFTED6" })
#define NVRM_QMD_CBUF_ADDR_UPPER(i) \
	((nvrm_qmd_field){ 1376 + (i) * 64, 1394 + (i) * 64, \
	    "CONSTANT_BUFFER_ADDR_UPPER_SHIFTED6" })
#define NVRM_QMD_CBUF_SIZE(i) \
	((nvrm_qmd_field){ 1395 + (i) * 64, 1407 + (i) * 64, \
	    "CONSTANT_BUFFER_SIZE_SHIFTED4" })
#define NVRM_QMD_CBUF_VALID(i) \
	((nvrm_qmd_field){ 1856 + (i) * 4, 1856 + (i) * 4, \
	    "CONSTANT_BUFFER_VALID" })

#define NVRM_QMD_VERSION_MAJOR	5
#define NVRM_QMD_VERSION_MINOR	0
#define NVRM_QMD_TYPE_GRID_CTA	2U	/* QMD_TYPE_GRID_CTA */
#define NVRM_QMD_GROUP_ID	0x1fU	/* the group NVIDIA's compiler stack uses */

/* The shifts of the shifted fields. */
#define NVRM_QMD_PROGRAM_SHIFT	4
#define NVRM_QMD_CBUF_ADDR_SHIFT	6
#define NVRM_QMD_CBUF_SIZE_SHIFT	4
#define NVRM_QMD_SHARED_SHIFT	7
#define NVRM_QMD_LOCAL_SHIFT	4

/* The classes a QMD of this layout is for: the two Blackwell compute classes,
 * BLACKWELL_COMPUTE_A and BLACKWELL_COMPUTE_B.  A later class is not assumed
 * to read the same layout: it needs a row of its own. */
#define NVRM_QMD_FIRST_CLASS	0xcdc0U
#define NVRM_QMD_LAST_CLASS	0xcec0U

/* Does value v fit the field? */
static inline int
nvrm_qmd_fits(nvrm_qmd_field f, uint64_t v)
{
	unsigned w = f.hi - f.lo + 1;

	return (w >= 64 || (v >> w) == 0);
}

/* Write v into the field.  v must fit (nvrm_qmd_fits()): a value that does
 * not is cut to the field's width, never written outside it.  The callers
 * in nvrm_cs_tab.c write only values the checks of the launch description
 * (check_desc in nvrm_compute.c) have bounded, and compute_test.c writes the
 * largest accepted value of every such field and reads it back.  The field
 * may span dword boundaries.  Time: O(width / 32); Space: O(1). */
static inline void
nvrm_qmd_set(uint32_t *qmd, nvrm_qmd_field f, uint64_t v)
{
	unsigned bit;

	for (bit = f.lo; bit <= f.hi; bit++) {
		uint32_t m = 1U << (bit % 32);

		if (((v >> (bit - f.lo)) & 1U) != 0)
			qmd[bit / 32] |= m;
		else
			qmd[bit / 32] &= ~m;
	}
}

static inline uint64_t
nvrm_qmd_get(const uint32_t *qmd, nvrm_qmd_field f)
{
	uint64_t v = 0;
	unsigned bit;

	for (bit = f.lo; bit <= f.hi; bit++)
		if ((qmd[bit / 32] >> (bit % 32)) & 1U)
			v |= 1ULL << (bit - f.lo);
	return (v);
}

#endif /* _NVRM_QMD_H_ */
