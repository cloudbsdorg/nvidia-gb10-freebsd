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

/* The launch bits the fake does not model.  The semaphore type is checked
 * apart (one word is modelled, the other types are not) and so is REMAP (a
 * launch that copies nothing is taken, one that copies is not: the remap
 * constants are not kept). */
#define COPY_UNSUPPORTED_BITS	(NVRM_FAKE_COPY_LAUNCH_SRC_PHYSICAL | \
	NVRM_FAKE_COPY_LAUNCH_DST_PHYSICAL | NVRM_FAKE_COPY_LAUNCH_SCRUB)
#define COPY_PITCH_BITS		(NVRM_FAKE_COPY_LAUNCH_SRC_PITCH | \
	NVRM_FAKE_COPY_LAUNCH_DST_PITCH)

/*
 * The remap of the copy engine.  An element has `ndst` destination
 * components of `size` bytes each and `nsrc` source components of the same
 * size; LINE_LENGTH_IN counts elements.  Each destination component is
 * taken from a source component, from constant A or from constant B, or is
 * not written (the destination keeps its bytes).  A constant is 32 bits
 * and a component is at most four bytes: the low bytes of the constant, in
 * little endian order.
 *
 * The unit of LINE_LENGTH_IN is settled by NVIDIA's own use of the remap:
 * memset_common() and uvm_hal_volta_ce_memset_1/_4/_8() of
 * kernel-open/nvidia-uvm/uvm_volta_ce.c (MIT notice in the file; open-gpu-
 * kernel-modules tag 580.178.04, SHA-256
 * fd8758e28cf978335a97de557ee77e2f7c0797ff49f5363183fc99fbab657d3b).  A
 * 4-byte memset divides the size by 4 and pushes that as LINE_LENGTH_IN with
 * one 4-byte destination component taken from constant B; an 8-byte memset
 * divides by 8 and uses two 4-byte destination components (constant A, then
 * constant B); a 1-byte memset pushes the size with one 1-byte component.
 * The destination advances by length times the element size.  So the unit
 * is an element and an element is ndst * size bytes.
 */
static int
remap_element(nvrm_bchan *b, uint64_t in, uint64_t out, uint32_t elem)
{
	uint32_t comp = b->copy.remap_components;
	unsigned size = ((comp >> NVRM_FAKE_REMAP_SIZE_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;
	unsigned nsrc = ((comp >> NVRM_FAKE_REMAP_SRC_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;
	unsigned ndst = ((comp >> NVRM_FAKE_REMAP_DSTN_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;
	uint8_t src[NVRM_FAKE_REMAP_COMPONENTS_MAX * NVRM_FAKE_REMAP_COMPONENTS_MAX];
	uint8_t dst[sizeof(src)];
	unsigned d, k, from;
	int need_src = 0, need_dst = 0;

	(void)elem;
	for (d = 0; d < ndst; d++) {
		from = (comp >> NVRM_FAKE_REMAP_DST_SHIFT(d)) & NVRM_FAKE_REMAP_DST_MASK;
		need_src |= from < nsrc;
		need_dst |= from == NVRM_FAKE_REMAP_NO_WRITE;
		if (from > NVRM_FAKE_REMAP_NO_WRITE || (from < NVRM_FAKE_REMAP_CONST_A &&
		    from >= nsrc)) {
			/* a component that is not there: the channel dies, as it
			 * does for every other launch the engine cannot take */
			nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
			return (-1);
		}
	}
	if (need_src && nvrm_fake_chan_gpu_read(b, in, src, nsrc * size) != 0)
		return (-1);
	if (need_dst && nvrm_fake_chan_gpu_read(b, out, dst, ndst * size) != 0)
		return (-1);
	for (d = 0; d < ndst; d++) {
		from = (comp >> NVRM_FAKE_REMAP_DST_SHIFT(d)) & NVRM_FAKE_REMAP_DST_MASK;
		if (from == NVRM_FAKE_REMAP_NO_WRITE)
			continue;
		for (k = 0; k < size; k++)
			dst[d * size + k] = from < nsrc ? src[from * size + k] :
			    (uint8_t)((from == NVRM_FAKE_REMAP_CONST_A ?
			    b->copy.remap_a : b->copy.remap_b) >> (8 * k));
	}
	return (nvrm_fake_chan_gpu_write(b, out, dst, ndst * size));
}

static int
remap_line(nvrm_bchan *b, uint64_t in, uint64_t out, uint32_t elements)
{
	uint32_t comp = b->copy.remap_components, e;
	unsigned size = ((comp >> NVRM_FAKE_REMAP_SIZE_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;
	unsigned nsrc = ((comp >> NVRM_FAKE_REMAP_SRC_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;
	unsigned ndst = ((comp >> NVRM_FAKE_REMAP_DSTN_SHIFT) &
	    NVRM_FAKE_REMAP_FIELD_MASK) + 1;

	for (e = 0; e < elements; e++) {
		if (remap_element(b, in + (uint64_t)e * nsrc * size,
		    out + (uint64_t)e * ndst * size, e) != 0)
			return (-1);
		b->counts.bytes_copied += ndst * size;
	}
	return (0);
}

/* One word released after the copy: the payload goes to the semaphore address. */
static int
copy_release(nvrm_bchan *b, uint32_t sem)
{
	uint64_t va = ((uint64_t)b->copy.sem_hi << NVRM_WORD_BITS) | b->copy.sem_lo;

	if (sem == 0)
		return (RUN_OK);
	if (nvrm_fake_chan_gpu_write(b, va, &b->copy.sem_payload,
	    sizeof(b->copy.sem_payload)) != 0)
		return (RUN_BAD);
	return (RUN_OK);
}

static int
copy_launch(nvrm_bchan *b, uint32_t data)
{
	uint32_t type = data & NVRM_FAKE_COPY_TYPE_MASK;
	uint32_t lines, i;
	uint64_t in, out;

	uint32_t sem = (data & NVRM_FAKE_COPY_SEM_MASK) >> NVRM_FAKE_COPY_SEM_SHIFT;

	if ((data & COPY_UNSUPPORTED_BITS) != 0 ||
	    (data & COPY_PITCH_BITS) != COPY_PITCH_BITS ||
	    type == NVRM_FAKE_COPY_TYPE_INVALID ||
	    (sem != 0 && sem != NVRM_FAKE_COPY_SEM_ONE_WORD)) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	b->counts.copies++;
	if (type == NVRM_FAKE_COPY_TYPE_NONE)
		return (copy_release(b, sem));
	lines = (data & NVRM_FAKE_COPY_LAUNCH_MULTI_LINE) != 0 ?
	    b->copy.line_count : 1;
	for (i = 0; i < lines; i++) {
		in = b->copy.in + (uint64_t)i * b->copy.pitch_in;
		out = b->copy.out + (uint64_t)i * b->copy.pitch_out;
		if (((data & NVRM_FAKE_COPY_LAUNCH_REMAP) != 0 ?
		    remap_line(b, in, out, b->copy.line_length) :
		    copy_line(b, in, out, b->copy.line_length)) != 0)
			return (RUN_BAD);
	}
	return (copy_release(b, sem));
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
	case NVRM_FAKE_COPY_SET_SEMAPHORE_A:
		b->copy.sem_hi = data & NVRM_FAKE_COPY_SEM_ADDR_UPPER_MASK;
		break;
	case NVRM_FAKE_COPY_SET_SEMAPHORE_B:
		b->copy.sem_lo = data;
		break;
	case NVRM_FAKE_COPY_SET_SEMAPHORE_PAYLOAD:
		b->copy.sem_payload = data;
		break;
	case NVRM_FAKE_COPY_REMAP_CONST_A:
		b->copy.remap_a = data;
		break;
	case NVRM_FAKE_COPY_REMAP_CONST_B:
		b->copy.remap_b = data;
		break;
	case NVRM_FAKE_COPY_REMAP_COMPONENTS:
		b->copy.remap_components = data;
		break;
	case NVRM_FAKE_COPY_LAUNCH_DMA:
		return (copy_launch(b, data));
	default:
		b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}
