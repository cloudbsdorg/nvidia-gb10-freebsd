/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * qmd5.c - the QMD 5.0 layout and launch sequence of the compute classes
 * the Blackwell chips share (chips/gb10x and chips/gb20x name the row in their
 * nvrm_chip).  The core (nvrm_cs.c) walks the rows the chips name.
 *
 * The row serves the Blackwell compute classes, BLACKWELL_COMPUTE_A
 * (0xCDC0) and BLACKWELL_COMPUTE_B (0xCEC0): QMD version 5.0 and the launch
 * sequence NVK's dispatch uses for them (SET_OBJECT, the two memory windows,
 * the scheduler cache invalidate, SEND_PCAS_A, SEND_SIGNALING_PCAS2_B,
 * WAIT_FOR_IDLE).  The values are those of the MIT-licensed class headers
 * (clc3c0.h, clc6c0.h, clcec0.h) and of the QMDV05_00 layout (nvrm_qmd.h).  A
 * Volta-and-later class has no program region to set (the QMD carries the
 * program's address).  The local memory sizes are SHIFTED4 here (clcdc0qmd.h
 * QMDV05_00: LOW MW(1199:1184), HIGH MW(1215:1200)).
 */
#include "qmd_layout.h"

static const nvrm_qmd_layout grid5 = {
	.major = NVRM_QMD_F_MAJOR_VERSION,
	.minor = NVRM_QMD_F_MINOR_VERSION,
	.call_limit = NVRM_QMD_F_API_VISIBLE_CALL_LIMIT,
	.type = NVRM_QMD_F_QMD_TYPE,
	.group = NVRM_QMD_F_QMD_GROUP_ID,
	.program_lo = NVRM_QMD_F_PROGRAM_ADDRESS_LOWER,
	.program_hi = NVRM_QMD_F_PROGRAM_ADDRESS_UPPER,
	.grid = { NVRM_QMD_F_GRID_WIDTH, NVRM_QMD_F_GRID_HEIGHT,
	    NVRM_QMD_F_GRID_DEPTH },
	.threads = { NVRM_QMD_F_THREADS_X, NVRM_QMD_F_THREADS_Y,
	    NVRM_QMD_F_THREADS_Z },
	.registers = NVRM_QMD_F_REGISTER_COUNT,
	.barriers = NVRM_QMD_F_BARRIER_COUNT,
	.shared = NVRM_QMD_F_SHARED_SIZE,
	.min_sm = NVRM_QMD_F_MIN_SM_CONFIG,
	.max_sm = NVRM_QMD_F_MAX_SM_CONFIG,
	.target_sm = NVRM_QMD_F_TARGET_SM_CONFIG,
	.local_low = NVRM_QMD_F_LOCAL_LOW,
	.local_high = NVRM_QMD_F_LOCAL_HIGH,
	.cb_lo = NVRM_QMD_CBUF_ADDR_LOWER(0),
	.cb_hi = NVRM_QMD_CBUF_ADDR_UPPER(0),
	.cb_size = NVRM_QMD_CBUF_SIZE(0),
	.cb_valid = NVRM_QMD_CBUF_VALID(0),
	.program_shift = NVRM_QMD_PROGRAM_SHIFT,
	.shared_shift = NVRM_QMD_SHARED_SHIFT,
	.cb_shift = NVRM_QMD_CBUF_ADDR_SHIFT,
	.valid_stride = 4,
	.local_shift = NVRM_QMD_LOCAL_SHIFT,
};

static const uint32_t qmd5_classes[] = { NVRM_QMD_CLASS_A, NVRM_QMD_CLASS_B };

const nvrm_cs_class nvrm_cs_qmd5 = {
	.name = "QMD 5.0",
	.classes = qmd5_classes,
	.nclasses = nitems(qmd5_classes),
	.qmd_major = NVRM_QMD_VERSION_MAJOR,
	.lmem_max_sm = NVRM_LMEM_MAX_SM_COUNT,
	.qmd_minor = NVRM_QMD_VERSION_MINOR,
	.qmd_bytes = NVRM_QMD_BYTES,
	.layout = &grid5,
	.shared_window = NVRM_SHARED_WINDOW_BASE,
	.local_window = NVRM_LOCAL_WINDOW_BASE,
	QMD_PCAS2,
	.launch_words = nvrm_cs_launch_words,
};
