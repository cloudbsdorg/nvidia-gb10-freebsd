/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan_methods.c - the host semaphore, the host methods and the
 *   pitch copy of the fake channel engine.
 */

#include <stdint.h>

#include "nvrm_fake_chan_priv.h"

static uint64_t
sem_address(const nvrm_bchan *b)
{
	return ((uint64_t)(b->sem_lo & NVRM_FAKE_SEM_ADDR_LOW_MASK) |
	    ((uint64_t)(b->sem_hi & NVRM_VA_UPPER_MASK) << NVRM_WORD_BITS));
}

static uint64_t
sem_payload(const nvrm_bchan *b)
{
	return ((uint64_t)b->payload_lo | ((uint64_t)b->payload_hi << NVRM_WORD_BITS));
}

static int
sem_readback(nvrm_bchan *b, int wide, uint64_t *value)
{
	uint32_t lo = 0;

	*value = 0;
	if (wide) {
		if (nvrm_fake_chan_gpu_read(b, sem_address(b), value,
		    sizeof(*value)) != 0)
			return (RUN_BAD);
	} else {
		if (nvrm_fake_chan_gpu_read(b, sem_address(b), &lo,
		    sizeof(lo)) != 0)
			return (RUN_BAD);
		*value = lo;
	}
	return (RUN_OK);
}

static int
sem_execute(nvrm_bchan *b, uint32_t data)
{
	uint64_t value, payload = sem_payload(b);
	int wide = (data & NVRM_SEM_PAYLOAD_64) != 0;
	int rc;

	switch (data & 7U) {
	case NVRM_SEM_RELEASE:
		rc = wide ? nvrm_fake_chan_gpu_write(b, sem_address(b),
		    &payload,
		    sizeof(payload)) : nvrm_fake_chan_gpu_write(b,
		        sem_address(b), &payload,
		    sizeof(uint32_t));
		if (rc != 0)
			return (RUN_BAD);
		b->counts.releases++;
		/* The GPU released a semaphore: the waiters of the client
		 * wake, as they do on the device. */
		nvrm_fake_event_raise(b->core->cl->bc);
		nvrm_fake_chan_progress();
		break;
	case NVRM_SEM_ACQUIRE:
		b->counts.acquires++;
		rc = sem_readback(b, wide, &value);
		if (rc != RUN_OK)
			return (rc);
		if (wide ? value != payload :
		    (uint32_t)value != (uint32_t)payload)
			return (RUN_WAIT);
		break;
	case NVRM_SEM_ACQ_CIRC_GEQ:
		b->counts.acquires++;
		rc = sem_readback(b, wide, &value);
		if (rc != RUN_OK)
			return (rc);
		if (wide) {
			if ((int64_t)(value - payload) < 0)
				return (RUN_WAIT);
		} else if ((int32_t)((uint32_t)value - (uint32_t)payload) < 0)
			return (RUN_WAIT);
		break;
	default:
		b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}

int
nvrm_fake_chan_host_method(nvrm_bchan *b, unsigned subch, unsigned off,
    uint32_t data)
{
	switch (off) {
	case NVRM_MTHD_SET_OBJECT:
		if (data != 0 && data != b->granted[subch]) {
			nvrm_fake_chan_raise_fault(b,
			    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
			return (RUN_BAD);
		}
		b->bound[subch] = data;
		break;
	case NVRM_MTHD_NOP:
		b->counts.nops++;
		break;
	case NVRM_MTHD_SEM_ADDR_LO:
		b->sem_lo = data;
		break;
	case NVRM_MTHD_SEM_ADDR_HI:
		b->sem_hi = data;
		break;
	case NVRM_MTHD_SEM_PAYLOAD_LO:
		b->payload_lo = data;
		break;
	case NVRM_MTHD_SEM_PAYLOAD_HI:
		b->payload_hi = data;
		break;
	case NVRM_MTHD_SEM_EXECUTE:
		return (sem_execute(b, data));
	case NVRM_MTHD_WFI:
		break;
	default:
		b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}

static int
copy_line(nvrm_bchan *b, uint64_t in, uint64_t out, uint32_t bytes)
{
	uint8_t buf[4096];
	uint32_t n;

	while (bytes != 0) {
		n = bytes > sizeof(buf) ? sizeof(buf) : bytes;
		if (nvrm_fake_chan_gpu_read(b, in, buf,
		    n) != 0 || nvrm_fake_chan_gpu_write(b, out, buf, n) != 0)
			return (-1);
		in += n;
		out += n;
		bytes -= n;
		b->counts.bytes_copied += n;
	}
	return (0);
}

#define COPY_UNSUPPORTED_BITS	(NVRM_FAKE_COPY_LAUNCH_SEMAPHORE | \
	NVRM_FAKE_COPY_LAUNCH_REMAP | NVRM_FAKE_COPY_LAUNCH_SRC_PHYSICAL | \
	NVRM_FAKE_COPY_LAUNCH_DST_PHYSICAL | NVRM_FAKE_COPY_LAUNCH_SCRUB)
#define COPY_PITCH_BITS		(NVRM_FAKE_COPY_LAUNCH_SRC_PITCH | \
	NVRM_FAKE_COPY_LAUNCH_DST_PITCH)

static int
copy_launch(nvrm_bchan *b, uint32_t data)
{
	uint32_t type = data & NVRM_FAKE_COPY_TYPE_MASK;
	uint32_t lines, i;
	uint64_t in, out;

	if ((data & COPY_UNSUPPORTED_BITS) != 0 ||
	    (data & COPY_PITCH_BITS) != COPY_PITCH_BITS ||
	    type == NVRM_FAKE_COPY_TYPE_INVALID) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	b->counts.copies++;
	if (type == NVRM_FAKE_COPY_TYPE_NONE)
		return (RUN_OK);
	lines = (data & NVRM_FAKE_COPY_LAUNCH_MULTI_LINE) != 0 ?
	    b->copy.line_count : 1;
	for (i = 0; i < lines; i++) {
		in = b->copy.in + (uint64_t)i * b->copy.pitch_in;
		out = b->copy.out + (uint64_t)i * b->copy.pitch_out;
		if (copy_line(b, in, out, b->copy.line_length) != 0)
			return (RUN_BAD);
	}
	return (RUN_OK);
}

int
nvrm_fake_chan_copy_method(nvrm_bchan *b, unsigned off, uint32_t data)
{
	switch (off) {
	case NVRM_FAKE_COPY_OFFSET_IN_UPPER:
		b->copy.in = (b->copy.in & NVRM_WORD_MASK) |
		    ((uint64_t)(data & NVRM_VA_UPPER_MASK) << NVRM_WORD_BITS);
		break;
	case NVRM_FAKE_COPY_OFFSET_IN_LOWER:
		b->copy.in = (b->copy.in & ~NVRM_WORD_MASK) | data;
		break;
	case NVRM_FAKE_COPY_OFFSET_OUT_UPPER:
		b->copy.out = (b->copy.out & NVRM_WORD_MASK) |
		    ((uint64_t)(data & NVRM_VA_UPPER_MASK) << NVRM_WORD_BITS);
		break;
	case NVRM_FAKE_COPY_OFFSET_OUT_LOWER:
		b->copy.out = (b->copy.out & ~NVRM_WORD_MASK) | data;
		break;
	case NVRM_FAKE_COPY_PITCH_IN:
		b->copy.pitch_in = data;
		break;
	case NVRM_FAKE_COPY_PITCH_OUT:
		b->copy.pitch_out = data;
		break;
	case NVRM_FAKE_COPY_LINE_LENGTH_IN:
		b->copy.line_length = data;
		break;
	case NVRM_FAKE_COPY_LINE_COUNT:
		b->copy.line_count = data;
		break;
	case NVRM_FAKE_COPY_LAUNCH_DMA:
		return (copy_launch(b, data));
	default:
		b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}
