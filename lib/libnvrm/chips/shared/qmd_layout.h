/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef NVRM_QMD_LAYOUT_H
#define NVRM_QMD_LAYOUT_H

#include <sys/param.h>
#include "nvrm_qmd.h"
#include "nvrm_methods.h"

typedef struct nvrm_qmd_layout {
	nvrm_qmd_field major, minor, call_limit, global_cache, type, group;
	nvrm_qmd_field program_lo, program_hi, grid[3], threads[3];
	nvrm_qmd_field registers, barriers, shared, min_sm, max_sm, target_sm;
	nvrm_qmd_field cb_lo, cb_hi, cb_size, cb_valid;
	/* the local memory per thread (the low and the high size; the high one
	 * stays 0, as NAK's QMD code does), and the shift of the sizes */
	nvrm_qmd_field local_low, local_high;
	unsigned program_shift, shared_shift, cb_shift, valid_stride, local_shift;
} nvrm_qmd_layout;

/* The CB records are 64 bits apart. Validity bits have a separate stride. */
static inline nvrm_qmd_field
cb_field(nvrm_qmd_field field, unsigned index, unsigned stride)
{
	field.lo += index * stride;
	field.hi += index * stride;
	return (field);
}

#define MW_FIELD(name, hi, lo) { lo, hi, #name }
#define QMD_PCAS2 \
	.signal_method = NVRM_CMTHD_SEND_SIGNALING_PCAS2_B, \
	.signal_data = NVRM_PCAS_INVALIDATE_COPY_SCHEDULE

/* MIT clc3c0qmd.h QMDV02_02 and clc6c0qmd.h QMDV03_00. */
#define QMD_RASTER_FIELDS \
	.major = MW_FIELD(QMD_MAJOR_VERSION, 583, 580), \
	.minor = MW_FIELD(QMD_VERSION, 579, 576), \
	.call_limit = MW_FIELD(API_VISIBLE_CALL_LIMIT, 378, 378), \
	.global_cache = MW_FIELD(SM_GLOBAL_CACHING_ENABLE, 134, 134), \
	.program_lo = MW_FIELD(PROGRAM_ADDRESS_LOWER, 1567, 1536), \
	.program_hi = MW_FIELD(PROGRAM_ADDRESS_UPPER, 1584, 1568), \
	.grid = { MW_FIELD(CTA_RASTER_WIDTH, 415, 384), \
	    MW_FIELD(CTA_RASTER_HEIGHT, 431, 416), \
	    MW_FIELD(CTA_RASTER_DEPTH, 463, 448) }, \
	.threads = { MW_FIELD(CTA_THREAD_DIMENSION0, 607, 592), \
	    MW_FIELD(CTA_THREAD_DIMENSION1, 623, 608), \
	    MW_FIELD(CTA_THREAD_DIMENSION2, 639, 624) }, \
	.registers = MW_FIELD(REGISTER_COUNT_V, 656, 648), \
	.shared = MW_FIELD(SHARED_MEMORY_SIZE, 561, 544), \
	.cb_lo = MW_FIELD(CONSTANT_BUFFER_ADDR_LOWER, 1055, 1024), \
	.cb_hi = MW_FIELD(CONSTANT_BUFFER_ADDR_UPPER, 1072, 1056), \
	.cb_size = MW_FIELD(CONSTANT_BUFFER_SIZE_SHIFTED4, 1087, 1075), \
	.cb_valid = MW_FIELD(CONSTANT_BUFFER_VALID, 640, 640), \
	.valid_stride = 1

#endif
