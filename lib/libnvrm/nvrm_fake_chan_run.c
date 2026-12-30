/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan_run.c - how the fake channel engine runs a pushbuffer:
 *   frames, entries and the lag mode.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_fake_chan_priv.h"

static int
run_method(nvrm_bchan *b, unsigned subch, unsigned off, uint32_t data)
{
	b->counts.methods++;
	if (off < NVRM_FAKE_HOST_METHOD_LIMIT)
		return (nvrm_fake_chan_host_method(b, subch, off, data));
	/* The hardware refuses any method of a subchannel with no object bound
	 * to it: the user of the channel binds the class first (SET_OBJECT).
	 * Not one method is ignored silently on an unbound subchannel. */
	if (b->bound[subch] == 0) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (subch == NVRM_SUBCH_COMPUTE &&
	    nvrm_cs_class_find(b->granted[subch]) != NULL)
		return (nvrm_fake_chan_compute_method(b, off, data));
	/* a bound subchannel has the class it was granted */
	if (subch == NVRM_FAKE_SUBCH_COPY)
		return (nvrm_fake_chan_copy_method(b, off, data));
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
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (count > b->pb_dwords - pos - 1) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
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
	else if (nvrm_fake_chan_gpu_read(b,
	    b->ring_va + (uint64_t)b->gp_get * 8, entry,
	    sizeof(entry)) != 0)
		return (NVRM_E_RM);
	va = nvrm_gp_decode_va(entry[0], entry[1]);
	dwords = nvrm_gp_decode_dwords(entry[1]);
	bytes = (size_t)dwords * sizeof(uint32_t);
	b->pb = NVRM_CALLOC(1, bytes);
	if (b->pb == NULL)
		return (NVRM_E_NOMEM);
	if (nvrm_fake_chan_gpu_read(b, va, b->pb, bytes) != 0) {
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
	if (nvrm_fake_chan_gpu_read(b, b->ring_va + (uint64_t)b->gp_get * 8,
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

int
nvrm_fake_chan_run_entries(nvrm_bchan *b, unsigned max_entries)
{
	unsigned done = 0;
	int rc;

	/* The engine of a client this process does not own is not run: a fork
	 * child must not touch the parent's channel. */
	if (!nvrm_owner_is_me(&b->core->cl->owner))
		return (NVRM_E_DENIED);
	while (done < max_entries && (b->gp_get != b->gp_put || b->fetched) &&
	    b->error == 0) {
		if (nvrm_fake_chan_is_lag && b->fetched < LAG_DEPTH && b->gp_get != b->gp_put) {
			rc = fetch_entry(b);
			if (rc != NVRM_OK)	/* a fault is on the channel */
				return (NVRM_OK);
			done++;
			nvrm_fake_chan_progress();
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
		nvrm_fake_chan_progress();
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
void
nvrm_fake_chan_run_auto(void)
{
	nvrm_bchan *b;
	uint64_t before;
	int again;

	do {
		again = 0;
		for (b = nvrm_fake_chan_list; b != NULL; b = b->next) {
			before = position(b);
			(void)nvrm_fake_chan_run_entries(b, b->entries);
			if (before != position(b))
				again = 1;
		}
	} while (again != 0);
}
