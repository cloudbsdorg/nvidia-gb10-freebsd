/* SPDX-License-Identifier: BSD-2-Clause
 * MIT clcbc0qmd.h QMDV04_00. As in NAK Qmd4_0::new, TYPE and GROUP
 * stay zero. Only the constant buffer addresses are shifted.
 */
#include <class/clcbc0.h>
#include "qmd_layout.h"

static const nvrm_qmd_layout grid4 = {
	.major = MW_FIELD(QMD_MAJOR_VERSION, 583, 580),
	.minor = MW_FIELD(QMD_MINOR_VERSION, 579, 576),
	.call_limit = MW_FIELD(API_VISIBLE_CALL_LIMIT, 568, 568),
	.program_lo = MW_FIELD(PROGRAM_ADDRESS_LOWER, 1247, 1216),
	.program_hi = MW_FIELD(PROGRAM_ADDRESS_UPPER, 1272, 1248),
	.grid = { MW_FIELD(GRID_WIDTH, 1055, 1024),
	    MW_FIELD(GRID_HEIGHT, 1071, 1056), MW_FIELD(GRID_DEPTH, 1103, 1088) },
	.threads = { MW_FIELD(CTA_THREAD_DIMENSION0, 1167, 1152),
	    MW_FIELD(CTA_THREAD_DIMENSION1, 1183, 1168),
	    MW_FIELD(CTA_THREAD_DIMENSION2, 1199, 1184) },
	.registers = MW_FIELD(REGISTER_COUNT, 1208, 1200),
	.barriers = MW_FIELD(BARRIER_COUNT, 1215, 1211),
	.shared = MW_FIELD(SHARED_MEMORY_SIZE, 601, 584),
	.min_sm = MW_FIELD(MIN_SM_CONFIG_SHARED_MEM_SIZE, 613, 608),
	.max_sm = MW_FIELD(MAX_SM_CONFIG_SHARED_MEM_SIZE, 619, 614),
	.target_sm = MW_FIELD(TARGET_SM_CONFIG_SHARED_MEM_SIZE, 625, 620),
	.cb_lo = MW_FIELD(CONSTANT_BUFFER_ADDR_LOWER_SHIFTED6, 1567, 1536),
	.cb_hi = MW_FIELD(CONSTANT_BUFFER_ADDR_UPPER_SHIFTED6, 1586, 1568),
	.cb_size = MW_FIELD(CONSTANT_BUFFER_SIZE_SHIFTED4, 1599, 1587),
	.cb_valid = MW_FIELD(CONSTANT_BUFFER_VALID, 416, 416),
	/* clcbc0qmd.h QMDV04_00: SHADER_LOCAL_MEMORY_LOW_SIZE MW(535:512),
	 * _HIGH_SIZE MW(567:544) */
	.local_low = MW_FIELD(SHADER_LOCAL_MEMORY_LOW_SIZE, 535, 512),
	.local_high = MW_FIELD(SHADER_LOCAL_MEMORY_HIGH_SIZE, 567, 544),
	.cb_shift = 6, .valid_stride = 4,
};

static const uint32_t classes[] = { HOPPER_COMPUTE_A };

const nvrm_cs_class nvrm_cs_gh100 = {
	.name = "QMD 4.0",
	.classes = classes, .nclasses = nitems(classes),
	.qmd_major = 4, .qmd_minor = 0, .qmd_bytes = 384,
	.lmem_max_sm = NVRM_LMEM_MAX_SM_COUNT,
	.layout = &grid4,
	.shared_window = NVRM_SHARED_WINDOW_BASE,
	.local_window = NVRM_LOCAL_WINDOW_BASE,
	QMD_PCAS2,
	.launch_words = nvrm_cs_launch_words,
};
