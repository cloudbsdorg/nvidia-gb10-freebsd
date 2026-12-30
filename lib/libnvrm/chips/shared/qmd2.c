/* SPDX-License-Identifier: BSD-2-Clause
 * NAK qmd.rs selects clc3c0qmd.h QMDV02_02 through TURING_COMPUTE_A.
 */
#include <class/clc5c0.h>
#include "qmd_layout.h"

static const nvrm_qmd_layout raster2 = {
	QMD_RASTER_FIELDS,
	.barriers = MW_FIELD(BARRIER_COUNT, 959, 955),
	.min_sm = MW_FIELD(MIN_SM_CONFIG_SHARED_MEM_SIZE, 568, 562),
	.max_sm = MW_FIELD(MAX_SM_CONFIG_SHARED_MEM_SIZE, 575, 569),
	.target_sm = MW_FIELD(TARGET_SM_CONFIG_SHARED_MEM_SIZE, 663, 657),
	/* clc3c0qmd.h QMDV02_02: SHADER_LOCAL_MEMORY_LOW_SIZE MW(951:928),
	 * _HIGH_SIZE MW(983:960); _CRS_SIZE MW(1015:992) stays 0 (the class
	 * is Volta or later: NAK's crs_size is 0 for sm70 and above) */
	.local_low = MW_FIELD(SHADER_LOCAL_MEMORY_LOW_SIZE, 951, 928),
	.local_high = MW_FIELD(SHADER_LOCAL_MEMORY_HIGH_SIZE, 983, 960),
};

static const uint32_t classes[] = { TURING_COMPUTE_A };

const nvrm_cs_class nvrm_cs_tu10x = {
	.name = "QMD 2.2",
	.classes = classes, .nclasses = nitems(classes),
	.qmd_major = 2, .qmd_minor = 2, .qmd_bytes = 256,
	.lmem_max_sm = NVRM_LMEM_MAX_SM_COUNT,
	.layout = &raster2,
	.shared_window = NVRM_SHARED_WINDOW_SMALL,
	.local_window = NVRM_LOCAL_WINDOW_BASE,
	.signal_method = NVRM_CMTHD_SEND_SIGNALING_PCAS_B,
	.signal_data = NVRM_PCAS_INVALIDATE | NVRM_PCAS_SCHEDULE,
	.launch_words = nvrm_cs_launch_words,
};
