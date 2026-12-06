/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan_compute.c - the compute launch of the fake channel engine:
 *   the QMD check and the one program it runs.
 */

#include <stdint.h>
#include <string.h>

#include "nvrm_fake_chan_priv.h"

/* Fields of a QMD the hardware refuses when they are zero. */
static const nvrm_qmd_field qmd_nonzero[] = {
	NVRM_QMD_F_GRID_WIDTH, NVRM_QMD_F_GRID_HEIGHT, NVRM_QMD_F_GRID_DEPTH,
	NVRM_QMD_F_THREADS_X, NVRM_QMD_F_THREADS_Y, NVRM_QMD_F_THREADS_Z,
	NVRM_QMD_F_REGISTER_COUNT
};

/* Does the hardware take this QMD?  The version, the type, a grid and a
 * block that are not empty, registers, a program at a 128-byte boundary and
 * a constant buffer 0 that holds the parameters. */
static int
qmd_ok(const uint32_t *q, uint64_t prog)
{
	unsigned i;

	if (nvrm_qmd_get(q,
	    NVRM_QMD_F_MAJOR_VERSION) != NVRM_QMD_VERSION_MAJOR ||
	    nvrm_qmd_get(q, NVRM_QMD_F_QMD_TYPE) != NVRM_QMD_TYPE_GRID_CTA)
		return (0);
	/* Time: O(fields).  Space: O(1). */
	for (i = 0; i < nitems(qmd_nonzero); i++)
		if (nvrm_qmd_get(q, qmd_nonzero[i]) == 0)
			return (0);
	if (prog == 0 || (prog % 128) != 0)
		return (0);
	/* The fake GPU runs the probe's kernel, which reads the grid, the block
	 * and one parameter from constant buffer 0 (nvrm_compute_abi.h): a QMD
	 * with no such buffer is one this fake cannot run, so it refuses it.
	 * The library's description check does not ask for buffer 0, because
	 * a kernel of another program need not read it: the two are
	 * not the same rule on purpose (the fake models this one kernel). */
	return (nvrm_qmd_get(q, NVRM_QMD_CBUF_VALID(0)) != 0 &&
	    nvrm_qmd_get(q, NVRM_QMD_CBUF_SIZE(0)) >=
	    (NVRM_CB0_PARAMS + 12 + NVRM_QMD_CBUF_UNIT_BYTES - 1) /
	    NVRM_QMD_CBUF_UNIT_BYTES);
}

/*
 * The compute launch: read the QMD, check it and run the one kernel the fake
 * knows.  A QMD the hardware would refuse faults the channel, with the
 * unsupported-method error.
 */
static int
compute_launch(nvrm_bchan *b)
{
	uint32_t q[NVRM_QMD_DWORDS], cb[(NVRM_CB0_PARAMS + 12) / 4];
	uint8_t code[sizeof(nvrm_fake_store_const_code)];
	uint64_t prog, cb_addr, target;
	uint32_t value;

	if (!b->shared_win || !b->local_win) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	/* SEND_PCAS_A holds the address shifted by 8: the QMD is 256-byte
	 * aligned by construction.  An address that is not mapped faults the
	 * channel in gpu_read(). */
	if (nvrm_fake_chan_gpu_read(b, b->pcas_qmd, q, sizeof(q)) != 0)
		return (RUN_BAD);
	prog = (nvrm_qmd_get(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER) |
	    (nvrm_qmd_get(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER) <<
	    NVRM_WORD_BITS)) <<
	    NVRM_QMD_PROGRAM_SHIFT;
	if (!qmd_ok(q, prog)) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (nvrm_fake_chan_gpu_read(b, prog, code, sizeof(code)) != 0)
		return (RUN_BAD);
	/* the cache fills on a miss and serves a hit, stale or not */
	if (!b->icache_valid || b->icache_va != prog) {
		memcpy(b->icache, code, sizeof(code));
		b->icache_va = prog;
		b->icache_valid = 1;
	}
	if (memcmp(b->icache, nvrm_fake_store_const_code,
	    sizeof(b->icache)) != 0) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	cb_addr = (nvrm_qmd_get(q, NVRM_QMD_CBUF_ADDR_LOWER(0)) |
	    (nvrm_qmd_get(q, NVRM_QMD_CBUF_ADDR_UPPER(0)) <<
	    NVRM_WORD_BITS)) <<
	    NVRM_QMD_CBUF_ADDR_SHIFT;
	if (nvrm_fake_chan_gpu_read(b, cb_addr, cb, sizeof(cb)) != 0)
		return (RUN_BAD);
	target = (uint64_t)cb[NVRM_CB0_PARAMS / 4] |
	    ((uint64_t)cb[NVRM_CB0_PARAMS / 4 + 1] << NVRM_WORD_BITS);
	value = cb[NVRM_CB0_PARAMS / 4 + 2];
	if (nvrm_fake_chan_gpu_write(b, target, &value, sizeof(value)) != 0)
		return (RUN_BAD);
	b->counts.launches++;
	nvrm_fake_chan_progress();
	return (RUN_OK);
}

/* A method the compute engine implements is refused while its class is not
 * bound on the subchannel (the hardware refuses any method of an unbound
 * subchannel; the fake knows the few it implements and ignores the others). */
static int
compute_bound(nvrm_bchan *b)
{
	if (b->bound[NVRM_SUBCH_COMPUTE] == b->granted[NVRM_SUBCH_COMPUTE])
		return (RUN_OK);
	nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	return (RUN_BAD);
}

int
nvrm_fake_chan_compute_method(nvrm_bchan *b, unsigned off, uint32_t data)
{
	int rc;

	switch (off) {
	case NVRM_CMTHD_SHARED_WINDOW_A:
	case NVRM_CMTHD_SHARED_WINDOW_B:
		rc = compute_bound(b);
		b->shared_win = 1;
		return (rc);
	case NVRM_CMTHD_LOCAL_WINDOW_A:
	case NVRM_CMTHD_LOCAL_WINDOW_B:
		rc = compute_bound(b);
		b->local_win = 1;
		return (rc);
	case NVRM_CMTHD_INVALIDATE_SHADER_CACHES:
		rc = compute_bound(b);
		if ((data & NVRM_INVALIDATE_SHADER_INSTRUCTION) != 0) {
			b->icache_valid = 0;
			b->counts.icache_invals++;
		}
		return (rc);
	case NVRM_CMTHD_SEND_PCAS_A:
		rc = compute_bound(b);
		b->pcas_qmd = (uint64_t)data << NVRM_PCAS_QMD_SHIFT;
		return (rc);
	case NVRM_CMTHD_SEND_SIGNALING_PCAS2_B:
		rc = compute_bound(b);
		if (rc == RUN_OK && data == NVRM_PCAS_INVALIDATE_COPY_SCHEDULE)
			return (compute_launch(b));
		if (rc == RUN_OK)
			b->counts.ignored++;
		return (rc);
	default:
		b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}
