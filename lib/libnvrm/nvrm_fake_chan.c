/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan.c - a software GPFIFO engine for the fake backend.  It reads
 * entries and pushbuffers through the fake software GPU, executes host
 * semaphore methods, pitch copies and compute launches, and isolates faults
 * to their channel.
 *
 * The compute engine takes the launch the way the hardware does (a class bound
 * with SET_OBJECT, the two memory windows set, SEND_PCAS_A naming a QMD and
 * SEND_SIGNALING_PCAS2_B scheduling it), checks the QMD it reads, and runs
 * exactly one program: the "store a constant to a global address" kernel of
 * nvrm_fake_kernel.h (it reads the address and the value from the parameters
 * in constant buffer 0, at 0x20, and writes the value).  Any other program is not executed: the channel
 * faults, because a software GPU cannot run SASS it does not know.
 */
#include <sys/param.h>
#include <sys/types.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "nvrm_internal.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include <nvrm/nvrm_compute.h>
#include <nvrm/nvrm_compute_abi.h>
#include "nvrm_cs.h"
#include "nvrm_fake_kernel.h"
#include "chips/shared/nvrm_qmd.h"

#define RUN_OK		0
#define RUN_WAIT	1
#define RUN_BAD		2

/* Lag mode: entries fetched ahead of the pushbuffer that is running. */
#define LAG_DEPTH	2

typedef struct fake_copy {
	uint64_t	in, out;
	uint32_t	pitch_in, pitch_out, line_length, line_count;
} fake_copy;

struct nvrm_bchan {
	struct nvrm_bchan	*next;
	nvrm_chan	*core;
	uint64_t	ring_va;
	uint32_t	entries, index;
	uint32_t	gp_get, gp_put, error;
	uint32_t	sem_lo, sem_hi, payload_lo, payload_hi;
	uint32_t	granted[8];	/* class granted on each subchannel */
	uint32_t	*pb;
	uint32_t	pb_dwords, pb_pos, pb_next;
	uint32_t	lag_entry[LAG_DEPTH][2]; /* fetched, oldest first */
	unsigned	fetched;	/* lag mode: entries fetched, not run */
	fake_copy	copy;
	uint32_t	bound[8];	/* class bound on each subchannel */
	uint64_t	pcas_qmd;	/* SEND_PCAS_A: the QMD address */
	int		shared_win, local_win;	/* the compute windows are set */
	/* The engine's instruction cache, as the hardware has it: one program,
	 * kept by its address.  A launch runs what the cache holds for the
	 * address, which is not what the memory holds now unless the cache was
	 * dropped (INVALIDATE_SHADER_CACHES with the instruction bit) since the
	 * code was written. */
	int		icache_valid;
	uint64_t	icache_va;
	uint8_t		icache[sizeof(nvrm_fake_store_const_code)];
	nvrm_fake_chan_counts_t counts;
	int		stall;	/* the second doorbell of this channel does not
				 * start the engine */
};

static pthread_mutex_t fake_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fake_cond = PTHREAD_COND_INITIALIZER;
static nvrm_bchan *channels;
static unsigned next_index;
static int manual, lag;
static uint32_t compute_class;	/* test seam: the compute class granted (0: the default) */
static unsigned read_fail;
static int quiesce_fails;
static uint64_t progress_count;
void (*nvrm_fake_chan_event_hook)(int);

/* Progress is announced with fake_lock held. */
static void
progress(void)
{
	progress_count++;
	pthread_cond_broadcast(&fake_cond);
}

static void
trace(int event)
{
	if (nvrm_fake_chan_event_hook != NULL)
		nvrm_fake_chan_event_hook(event);
}

static void
fault(nvrm_bchan *b, uint32_t code)
{
	if (b->error == 0) {
		b->error = code;
		progress();
	}
}

static int
gpu_read(nvrm_bchan *b, uint64_t va, void *buf, size_t len)
{
	if (read_fail != 0) {
		read_fail--;
		return (-1);
	}
	if (nvrm_fake_gpu_access(b->core->cl, va, buf, len, 0) == 0)
		return (0);
	fault(b, NVRM_FAKE_CHAN_ERR_MMU);
	return (-1);
}

static int
gpu_write(nvrm_bchan *b, uint64_t va, const void *buf, size_t len)
{
	if (nvrm_fake_gpu_access(b->core->cl, va, (void *)buf, len, 1) == 0)
		return (0);
	fault(b, NVRM_FAKE_CHAN_ERR_MMU);
	return (-1);
}

static int
fake_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	nvrm_bchan *b;
	const char *fail;

	*bp = NULL;
	/* The injected failure: the create is refused with a message of its
	 * own, so a caller that reads the reason of the refusal sees it
	 * (and not the message of a later call). */
	fail = getenv("NVRM_FAKE_FAIL");
	if (fail != NULL && strcmp(fail, "chancreate") == 0) {
		snprintf(err, errlen, "fake backend: the channel create "
		    "failed (injected)");
		return (NVRM_E_RM);
	}
	/* The injected refusal of a copy object on a graphics channel: what
	 * the RM backend answers today (a channel of the graphics engines
	 * cannot bind the copy class), so a caller that has a fallback can
	 * be tested against it. */
	if (fail != NULL && strcmp(fail, "nocopygraphics") == 0 &&
	    (cfg->engines & NVRM_ENG_COPY) != 0 &&
	    (cfg->engines & ~NVRM_ENG_COPY) != 0) {
		snprintf(err, errlen, "fake backend: the copy class cannot be "
		    "bound on a graphics channel (injected)");
		return (NVRM_E_NOTSUP);
	}
	b = NVRM_CALLOC(1, sizeof(*b));
	if (b == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	/* The stall, per channel: the second doorbell of this channel does
	 * not start the engine, so the work published for it is not
	 * answered.  The next doorbell (of any channel) runs the engine as
	 * usual, and the engine picks the stalled work up with it. */
	b->stall = (fail != NULL && strcmp(fail, "stall") == 0);
	memset(out, 0, sizeof(*out));
	out->cls_gpfifo = NVRM_FAKE_CLASS_GPFIFO;
	if ((cfg->engines & NVRM_ENG_3D) != 0)
		out->subch_class[0] = NVRM_FAKE_CLASS_3D;
	if ((cfg->engines & NVRM_ENG_COMPUTE) != 0)
		out->subch_class[1] = compute_class != 0 ? compute_class :
		    NVRM_FAKE_CLASS_COMPUTE;
	if ((cfg->engines & NVRM_ENG_I2M) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_I2M] = NVRM_FAKE_CLASS_I2M;
	if ((cfg->engines & NVRM_ENG_2D) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_2D] = NVRM_FAKE_CLASS_2D;
	if ((cfg->engines & NVRM_ENG_COPY) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_COPY] = NVRM_FAKE_CLASS_COPY;
	memcpy(b->granted, out->subch_class, sizeof(b->granted));
	b->core = cfg->core;
	b->ring_va = cfg->ring_va;
	b->entries = cfg->entries;
	pthread_mutex_lock(&fake_lock);
	b->index = next_index++;
	b->next = channels;
	channels = b;
	pthread_mutex_unlock(&fake_lock);
	*bp = b;
	return (NVRM_OK);
}

static void
fake_forget(nvrm_bchan *b)
{
	nvrm_bchan **pp;

	pthread_mutex_lock(&fake_lock);
	for (pp = &channels; *pp != b; pp = &(*pp)->next)
		;
	*pp = b->next;
	free(b->pb);
	b->pb = NULL;
	progress();
	pthread_mutex_unlock(&fake_lock);
	free(b);
}

static int
fake_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	fake_forget(b);
	return (NVRM_OK);
}

/*
 * The device side of a channel whose destroy was refused: the fake tries
 * again to stop the channel.  It succeeds unless the test seam says the
 * device refuses, which leaves the ring in use.
 */
static int
fake_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	int refuse;

	pthread_mutex_lock(&fake_lock);
	refuse = quiesce_fails;
	pthread_mutex_unlock(&fake_lock);
	if (refuse) {
		snprintf(err, errlen, "fake backend: the device refused to "
		    "stop the channel");
		return (NVRM_E_RM);
	}
	return (NVRM_OK);
}

static uint32_t
fake_gp_get(nvrm_bchan *b)
{
	uint32_t get;

	pthread_mutex_lock(&fake_lock);
	get = b->gp_get;
	pthread_mutex_unlock(&fake_lock);
	return (get);
}

static void
fake_gp_put(nvrm_bchan *b, uint32_t put)
{
	pthread_mutex_lock(&fake_lock);
	trace(NVRM_CHAN_EV_GP_PUT);
	b->gp_put = put;
	pthread_mutex_unlock(&fake_lock);
}

static uint32_t
fake_error(nvrm_bchan *b)
{
	uint32_t error;

	pthread_mutex_lock(&fake_lock);
	error = b->error;
	pthread_mutex_unlock(&fake_lock);
	return (error);
}

static uint64_t
fake_progress_gen(nvrm_bclient *bc)
{
	uint64_t gen;

	pthread_mutex_lock(&fake_lock);
	gen = progress_count;
	pthread_mutex_unlock(&fake_lock);
	return (gen);
}

static int
fake_wait(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_REALTIME, &ts);
	ts.tv_sec += (time_t)(slice_ns / NVRM_NSEC_PER_SEC);
	ts.tv_nsec += (long)(slice_ns % NVRM_NSEC_PER_SEC);
	if (ts.tv_nsec >= (long)NVRM_NSEC_PER_SEC) {
		ts.tv_sec++;
		ts.tv_nsec -= (long)NVRM_NSEC_PER_SEC;
	}
	pthread_mutex_lock(&fake_lock);
	if (progress_count == gen)
		(void)pthread_cond_timedwait(&fake_cond, &fake_lock, &ts);
	pthread_mutex_unlock(&fake_lock);
	return (0);
}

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
		if (gpu_read(b, sem_address(b), value, sizeof(*value)) != 0)
			return (RUN_BAD);
	} else {
		if (gpu_read(b, sem_address(b), &lo, sizeof(lo)) != 0)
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
		rc = wide ? gpu_write(b, sem_address(b), &payload,
		    sizeof(payload)) : gpu_write(b, sem_address(b), &payload,
		    sizeof(uint32_t));
		if (rc != 0)
			return (RUN_BAD);
		b->counts.releases++;
		/* The GPU released a semaphore: the waiters of the client
		 * wake, as they do on the device. */
		nvrm_fake_event_raise(b->core->cl->bc);
		progress();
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

static int
host_method(nvrm_bchan *b, unsigned subch, unsigned off, uint32_t data)
{
	switch (off) {
	case NVRM_MTHD_SET_OBJECT:
		if (data != 0 && data != b->granted[subch]) {
			fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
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
		if (gpu_read(b, in, buf, n) != 0 || gpu_write(b, out, buf, n) != 0)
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
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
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

static int
copy_method(nvrm_bchan *b, unsigned off, uint32_t data)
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

	if (nvrm_qmd_get(q, NVRM_QMD_F_MAJOR_VERSION) != NVRM_QMD_VERSION_MAJOR ||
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
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	/* SEND_PCAS_A holds the address shifted by 8: the QMD is 256-byte
	 * aligned by construction.  An address that is not mapped faults the
	 * channel in gpu_read(). */
	if (gpu_read(b, b->pcas_qmd, q, sizeof(q)) != 0)
		return (RUN_BAD);
	prog = (nvrm_qmd_get(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER) |
	    (nvrm_qmd_get(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER) <<
	    NVRM_WORD_BITS)) <<
	    NVRM_QMD_PROGRAM_SHIFT;
	if (!qmd_ok(q, prog)) {
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (gpu_read(b, prog, code, sizeof(code)) != 0)
		return (RUN_BAD);
	/* the cache fills on a miss and serves a hit, stale or not */
	if (!b->icache_valid || b->icache_va != prog) {
		memcpy(b->icache, code, sizeof(code));
		b->icache_va = prog;
		b->icache_valid = 1;
	}
	if (memcmp(b->icache, nvrm_fake_store_const_code,
	    sizeof(b->icache)) != 0) {
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	cb_addr = (nvrm_qmd_get(q, NVRM_QMD_CBUF_ADDR_LOWER(0)) |
	    (nvrm_qmd_get(q, NVRM_QMD_CBUF_ADDR_UPPER(0)) <<
	    NVRM_WORD_BITS)) <<
	    NVRM_QMD_CBUF_ADDR_SHIFT;
	if (gpu_read(b, cb_addr, cb, sizeof(cb)) != 0)
		return (RUN_BAD);
	target = (uint64_t)cb[NVRM_CB0_PARAMS / 4] |
	    ((uint64_t)cb[NVRM_CB0_PARAMS / 4 + 1] << NVRM_WORD_BITS);
	value = cb[NVRM_CB0_PARAMS / 4 + 2];
	if (gpu_write(b, target, &value, sizeof(value)) != 0)
		return (RUN_BAD);
	b->counts.launches++;
	progress();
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
	fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	return (RUN_BAD);
}

static int
compute_method(nvrm_bchan *b, unsigned off, uint32_t data)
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

static int
run_method(nvrm_bchan *b, unsigned subch, unsigned off, uint32_t data)
{
	b->counts.methods++;
	if (off < NVRM_FAKE_HOST_METHOD_LIMIT)
		return (host_method(b, subch, off, data));
	if (subch == NVRM_SUBCH_COMPUTE &&
	    nvrm_cs_class_find(b->granted[subch]) != NULL)
		return (compute_method(b, off, data));
	if (subch == NVRM_FAKE_SUBCH_COPY &&
	    b->granted[NVRM_FAKE_SUBCH_COPY] == NVRM_FAKE_CLASS_COPY)
		return (copy_method(b, off, data));
	b->counts.ignored++;
	return (RUN_OK);
}

/* Run one header.  A waiting acquire leaves pb_pos on its header, so the
 * acquire is retried after another channel makes progress. */
static int
run_frame(nvrm_bchan *b)
{
	uint32_t hdr = b->pb[b->pb_pos];
	unsigned pos = b->pb_pos;
	unsigned op = nvrm_method_op(hdr);
	unsigned subch = nvrm_method_subch(hdr);
	unsigned off = nvrm_method_address(hdr);
	unsigned count = nvrm_method_count(hdr);
	unsigned i, at;
	int rc = RUN_OK;

	if (op == NVRM_MTHD_OP_IMMD) {
		rc = run_method(b, subch, off, count);
		b->pb_pos = rc == RUN_WAIT ? pos : pos + 1;
		return (rc);
	}
	if (op != NVRM_MTHD_OP_INC && op != NVRM_MTHD_OP_NON_INC &&
	    op != NVRM_MTHD_OP_ONE_INC) {
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (count > b->pb_dwords - pos - 1) {
		fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	for (i = b->pb_next; i < count; i++) {
		at = op == NVRM_MTHD_OP_NON_INC ? off :
		    off + 4 * (op == NVRM_MTHD_OP_ONE_INC ? (i != 0) : i);
		rc = run_method(b, subch, at, b->pb[pos + 1 + i]);
		if (rc != RUN_OK) {
			b->pb_pos = rc == RUN_WAIT ? pos : pos + 1 + i;
			b->pb_next = rc == RUN_WAIT ? i : 0;
			return (rc);
		}
	}
	b->pb_next = 0;
	b->pb_pos = pos + 1 + count;
	return (RUN_OK);
}

static int
load_entry(nvrm_bchan *b)
{
	uint32_t entry[2];
	uint64_t va;
	uint32_t dwords;
	size_t bytes;

	if (b->fetched)
		memcpy(entry, b->lag_entry[0], sizeof(entry));
	else if (gpu_read(b, b->ring_va + (uint64_t)b->gp_get * 8, entry,
	    sizeof(entry)) != 0)
		return (NVRM_E_RM);
	va = nvrm_gp_decode_va(entry[0], entry[1]);
	dwords = nvrm_gp_decode_dwords(entry[1]);
	bytes = (size_t)dwords * sizeof(uint32_t);
	b->pb = NVRM_CALLOC(1, bytes);
	if (b->pb == NULL)
		return (NVRM_E_NOMEM);
	if (gpu_read(b, va, b->pb, bytes) != 0) {
		free(b->pb);
		b->pb = NULL;
		return (NVRM_E_RM);
	}
	b->pb_dwords = dwords;
	b->pb_pos = 0;
	return (NVRM_OK);
}

/* Lag mode: GP_GET moves when an entry is fetched, and the pushbuffer runs
 * later, as on hardware that fetches ahead of the engine.  A read that fails
 * leaves the entry where it is: the fetch is retried and the ring position
 * does not move past an entry the GPU never saw. */
static int
fetch_entry(nvrm_bchan *b)
{
	if (gpu_read(b, b->ring_va + (uint64_t)b->gp_get * 8,
	    b->lag_entry[b->fetched], sizeof(b->lag_entry[0])) != 0)
		return (NVRM_E_RM);
	b->fetched++;
	b->gp_get = (b->gp_get + 1) & (b->entries - 1);
	return (NVRM_OK);
}

/* The entry is finished: the ring position moves now, unless lag mode moved
 * it at the fetch. */
static void
finish_entry(nvrm_bchan *b)
{
	free(b->pb);
	b->pb = NULL;
	if (b->fetched != 0) {
		b->fetched--;
		memmove(b->lag_entry[0], b->lag_entry[1],
		    sizeof(b->lag_entry) - sizeof(b->lag_entry[0]));
	} else
		b->gp_get = (b->gp_get + 1) & (b->entries - 1);
	b->counts.entries++;
}

/* Run the pushbuffer that is loaded, frame by frame.  A wait or a fault on
 * the channel ends the run. */
static int
run_loaded(nvrm_bchan *b)
{
	int rc;

	while (b->pb_pos < b->pb_dwords) {
		rc = run_frame(b);
		if (rc == RUN_WAIT)
			return (RUN_WAIT);
		if (rc == RUN_BAD)
			return (RUN_BAD);
	}
	return (RUN_OK);
}

static int
run_entries(nvrm_bchan *b, unsigned max_entries)
{
	unsigned done = 0;
	int rc;

	/* The engine of a client this process does not own is not run: a fork
	 * child must not touch the parent's channel. */
	if (!nvrm_owner_is_me(&b->core->cl->owner))
		return (NVRM_E_DENIED);
	while (done < max_entries && (b->gp_get != b->gp_put || b->fetched) &&
	    b->error == 0) {
		if (lag && b->fetched < LAG_DEPTH && b->gp_get != b->gp_put) {
			rc = fetch_entry(b);
			if (rc != NVRM_OK)	/* a fault is on the channel */
				return (NVRM_OK);
			done++;
			progress();
			continue;
		}
		if (b->pb == NULL) {
			rc = load_entry(b);
			if (rc != NVRM_OK)	/* a fault is on the channel */
				return (rc == NVRM_E_NOMEM ? rc : NVRM_OK);
		}
		rc = run_loaded(b);
		if (rc != RUN_OK)	/* a wait or a fault on the channel */
			return (NVRM_OK);
		finish_entry(b);
		done++;
		progress();
	}
	return (NVRM_OK);
}

/* Where a channel stands: one value that changes on every step. */
static uint64_t
position(const nvrm_bchan *b)
{
	return ((uint64_t)b->gp_get * (LAG_DEPTH + 1) + b->fetched);
}

/* Run every channel until none moves.  A channel of a client this process
 * does not own is not run: run_entries refuses it. */
static void
run_auto(void)
{
	nvrm_bchan *b;
	uint64_t before;
	int again;

	do {
		again = 0;
		for (b = channels; b != NULL; b = b->next) {
			before = position(b);
			(void)run_entries(b, b->entries);
			if (before != position(b))
				again = 1;
		}
	} while (again != 0);
}

static void
fake_doorbell(nvrm_bchan *b)
{
	pthread_mutex_lock(&fake_lock);
	trace(NVRM_CHAN_EV_DOORBELL);
	b->counts.doorbells++;
	if (b->stall && b->counts.doorbells == NVRM_FAKE_STALL_DOORBELL) {
		/* The injected stall: the engine does not start for this
		 * doorbell, so the work published for it is not answered. */
	} else if (!manual) {
		run_auto();
	}
	pthread_mutex_unlock(&fake_lock);
}

void
nvrm_fake_chan_manual(int on)
{
	pthread_mutex_lock(&fake_lock);
	manual = on;
	pthread_mutex_unlock(&fake_lock);
}

void
nvrm_fake_chan_lag(int on)
{
	pthread_mutex_lock(&fake_lock);
	lag = on;
	pthread_mutex_unlock(&fake_lock);
}

int
nvrm_fake_chan_step(nvrm_chan *ch, unsigned max_entries)
{
	int rc;

	pthread_mutex_lock(&fake_lock);
	rc = run_entries(ch->b, max_entries);
	pthread_mutex_unlock(&fake_lock);
	return (rc);
}

/* Make the next nth GPU reads fail (0 disarms it).  A read error is not a
 * fault: the channel stays alive and the work is read again. */
void
nvrm_fake_chan_read_fail(unsigned nth)
{
	pthread_mutex_lock(&fake_lock);
	read_fail = nth;
	pthread_mutex_unlock(&fake_lock);
}

/* The fake device refuses to stop a channel whose destroy was refused
 * (0 disarms it): the ring stays in use until the client closes. */
void
nvrm_fake_chan_quiesce_fail(int on)
{
	pthread_mutex_lock(&fake_lock);
	quiesce_fails = on;
	pthread_mutex_unlock(&fake_lock);
}

/* How many channels the fake backend holds (tests). */
unsigned
nvrm_fake_chan_count(void)
{
	nvrm_bchan *b;
	unsigned n;

	pthread_mutex_lock(&fake_lock);
	for (n = 0, b = channels; b != NULL; b = b->next)
		n++;
	pthread_mutex_unlock(&fake_lock);
	return (n);
}

void
nvrm_fake_chan_fault(nvrm_chan *ch, uint32_t code)
{
	pthread_mutex_lock(&fake_lock);
	fault(ch->b, code);
	pthread_mutex_unlock(&fake_lock);
}

void
nvrm_fake_chan_compute_class(uint32_t cls)
{
	compute_class = cls;
}

nvrm_fake_chan_counts_t
nvrm_fake_chan_counts(nvrm_chan *ch)
{
	nvrm_fake_chan_counts_t counts;

	pthread_mutex_lock(&fake_lock);
	counts = ch->b->counts;
	pthread_mutex_unlock(&fake_lock);
	return (counts);
}

/*
 * The fake backend talks to no RM: it has no parameters of a channel
 * allocation to report, and says so.  The caller's structure is left
 * alone: there is nothing to report.
 */
static int
fake_alloc_get(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	(void)bc;
	(void)out;
	return (NVRM_E_NOTSUP);
}

nvrm_chan_ops nvrm_fake_chan_ops = {
	.copy_on_graphics = 1,
	.create = fake_create,
	.destroy = fake_destroy,
	.quiesce = fake_quiesce,
	.forget = fake_forget,
	.gp_get = fake_gp_get,
	.gp_put = fake_gp_put,
	.doorbell = fake_doorbell,
	.error = fake_error,
	.progress_gen = fake_progress_gen,
	.wait = fake_wait,
	.alloc_get = fake_alloc_get,
};
