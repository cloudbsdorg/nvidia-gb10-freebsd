/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_priv.h - what the files of the compute launches share
 * (nvrm_compute*.c).
 *
 *
 * The code here is backend-neutral and names no chip: a launch is a
 * pushbuffer and a QMD in memory the GPU reads, submitted through
 * nvrm_chan_submit().  The compute engine object itself is the channel's
 * (nvrm_rm_chan.c allocates one of the class the device lists, under the
 * channel).  What this file does is validate the kernel and place a launch in
 * a slot of the launch area; the QMD of the kernel and the launch sequence
 * (the subchannel binding, the compute state the class needs, the launch
 * method) come from the row of the class in the chips' launch rows (nvrm_cs.c).
 *
 * The launch area is system memory the GPU reads: NVRM_COMPUTE_SLOTS slots,
 * each
 * a QMD (up to 384 bytes, at the slot's 256-byte aligned start), the 128 bytes of
 * its pushbuffer, and its constant buffer 0 (nvrm_compute_abi.h).  A slot is
 * reused only after the point of the launch that used it has been reached.
 */
#ifndef NVRM_COMPUTE_PRIV_H
#define NVRM_COMPUTE_PRIV_H

#include "nvrm_internal.h"

#include <sys/param.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>
#include <nvrm/nvrm_compute_abi.h>
#include "nvrm_cs.h"
#include "nvrm_methods.h"

/* A slot: the QMD and the pushbuffer of a launch (512 bytes), then the
 * constant buffer 0 of the launch, which holds the kernel's parameters. */
#define SLOT_HEAD_BYTES	512U
#define SLOT_QMD_OFF	0U
#define SLOT_PB_OFF	384U
#define SLOT_CBUF_OFF	SLOT_HEAD_BYTES
/* constant buffer 0: the header of nvrm_compute_abi.h and the parameters,
 * rounded up so that the next slot's QMD stays 256-byte aligned */
#define CB0_MAX_BYTES	(NVRM_CB0_HEADER_BYTES + NVRM_COMPUTE_PARAM_MAX)
#define SLOT_CBUF_BYTES	((CB0_MAX_BYTES + 255U) & ~255U)
#define SLOT_BYTES	(SLOT_HEAD_BYTES + SLOT_CBUF_BYTES)
#define AREA_BYTES	((uint64_t)((NVRM_COMPUTE_SLOTS * SLOT_BYTES + 4095U) & \
			    ~4095U))
#define PB_MAX_DWORDS	((SLOT_HEAD_BYTES - SLOT_PB_OFF) / 4)
_Static_assert(NVRM_COMPUTE_SLOTS * SLOT_BYTES <= AREA_BYTES,
    "the slots must fit the launch area");
_Static_assert(SLOT_CBUF_OFF % NVRM_COMPUTE_CBUF_ALIGN == 0,
    "a slot's constant buffer must be 64-byte aligned");
_Static_assert(SLOT_QMD_OFF + NVRM_CS_QMD_MAX_BYTES <= SLOT_PB_OFF,
    "the QMD must end before its pushbuffer");
_Static_assert(NVRM_CS_MAX_WORDS <= PB_MAX_DWORDS,
    "a launch must fit its pushbuffer");
_Static_assert(SLOT_BYTES % NVRM_CS_QMD_ALIGN == 0,
    "every slot's QMD must be 256-byte aligned");

/* The addresses the QMD and the launch methods can name. */
#define VA_BITS		49
/* SEND_PCAS_A holds the address of the QMD shifted right by 8 in 32 bits
 * (QMD_ADDRESS_SHIFTED8, 31:0 in the headers of the compute classes cla0c0,
 * cla1c0, clb0c0, clb1c0, clc0c0, clc1c0, clc3c0, clc5c0, clc6c0 and clc7c0;
 * the headers of the later classes, clc9c0, clcbc0, clcdc0 and clcec0, hold
 * the class number only, so 32 bits is carried over for them until a source
 * says more): the launch area, where the QMD lives, must lie below 2^40, or
 * the address is cut and the engine reads another place. */
#define QMD_VA_BITS	40

/* The most the hardware options allow (the numbers NAK's QMD code uses). */
#define MAX_GPRS	255
#define MAX_BARRIERS	16
#define MAX_WARPS_LIMIT	64
#define MAX_BLOCKS_LIMIT	32
#define MAX_BLOCK_XY	1024
#define MAX_BLOCK_Z	64
#define MAX_GRID_YZ	65535

/* The local window ends at 4 GiB. The shared window is either
 * immediately below it or the next 4 GiB (NVK nvk_cmd_dispatch.c). */
static inline uint64_t
window_begin(const nvrm_cs_class *row)
{
	return (MIN(row->local_window, row->shared_window));
}

static inline uint64_t
window_end(const nvrm_cs_class *row)
{
	return (row->shared_window < row->local_window ?
	    NVRM_SHARED_WINDOW_BASE : NVRM_WINDOW_END);
}

int	nvrm_compute_in_windows(const nvrm_cs_class *row, uint64_t va,
	    uint64_t bytes);
int	nvrm_compute_size_ok(uint32_t size, size_t want);
int	nvrm_compute_check_desc(uint32_t cls, const nvrm_compute_desc *k, char *err,
	    size_t errlen);
void	nvrm_compute_msg_clear(nvrm_compute *c);
int	nvrm_compute_cfail(nvrm_compute *c, int rc, const char *fmt, ...);
int	nvrm_compute_cpass_locked(nvrm_compute *c, int rc);
int	nvrm_compute_cpass(nvrm_compute *c, int rc);
void	nvrm_compute_kernel_release(nvrm_compute_kernel *k);
/* The local memory area of a queue (nvrm_compute_lmem.c). */
/* The wait for the queue to go idle before the area grows lasts the timeout of
 * the launch that asks (as nvrm_chan_wait takes it). */
int	nvrm_compute_lmem_ensure(nvrm_compute *c, uint32_t per_thread,
	    uint64_t timeout_ns);
void	nvrm_compute_lmem_free(nvrm_compute *c);

#endif
