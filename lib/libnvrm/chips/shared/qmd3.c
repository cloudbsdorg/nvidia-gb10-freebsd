/* SPDX-License-Identifier: BSD-2-Clause
 * MIT clc6c0qmd.h, clc7c0qmd.h and clc9c0qmd.h QMDV03_00.
 */
#include <class/clc6c0.h>
#include <class/clc7c0.h>
#include <class/clc9c0.h>
#include "qmd_layout.h"

static const nvrm_qmd_layout raster3 = {
	QMD_RASTER_FIELDS,
	.barriers = MW_FIELD(BARRIER_COUNT, 767, 763),
	.min_sm = MW_FIELD(MIN_SM_CONFIG_SHARED_MEM_SIZE, 567, 562),
	.max_sm = MW_FIELD(MAX_SM_CONFIG_SHARED_MEM_SIZE, 574, 569),
	.target_sm = MW_FIELD(TARGET_SM_CONFIG_SHARED_MEM_SIZE, 662, 657),
};

static const uint32_t ampere[] = { AMPERE_COMPUTE_A, AMPERE_COMPUTE_B };
static const uint32_t ada[] = { ADA_COMPUTE_A };

#define QMD3_ROW(ids) { \
	.name = "QMD 3.0", \
	.classes = ids, .nclasses = nitems(ids), \
	.qmd_major = 3, .qmd_minor = 0, .qmd_bytes = 256, \
	.layout = &raster3, \
	.shared_window = NVRM_SHARED_WINDOW_SMALL, \
	.local_window = NVRM_LOCAL_WINDOW_BASE, \
	QMD_PCAS2, \
	.launch_words = nvrm_cs_launch_words, \
}

const nvrm_cs_class nvrm_cs_ga10x = QMD3_ROW(ampere);
const nvrm_cs_class nvrm_cs_ad10x = QMD3_ROW(ada);
