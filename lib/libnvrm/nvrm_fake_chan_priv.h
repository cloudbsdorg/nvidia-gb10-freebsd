/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan_priv.h - what the files of the fake backend's channel
 * engine share (nvrm_fake_chan*.c): the channel record, the engine's state
 * and the steps that run a pushbuffer through the fake software GPU.
 */
#ifndef NVRM_FAKE_CHAN_PRIV_H
#define NVRM_FAKE_CHAN_PRIV_H

#include "nvrm_internal.h"

#include <sys/param.h>
#include <sys/types.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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
	uint32_t	remap_a, remap_b, remap_components;
	uint32_t	sem_hi, sem_lo, sem_payload;	/* SET_SEMAPHORE_A, _B, _PAYLOAD */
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
	/* the local memory area as the methods set it: its address and the
	 * bytes of it for each TPC (0: none was set) */
	uint64_t	lmem_va, lmem_tpc_bytes;
	/* The engine's instruction cache, as the hardware has it: one program,
	 * kept by its address.  A launch runs what the cache holds for the
	 * address, which is not what the memory holds now unless the cache was
	 * dropped (INVALIDATE_SHADER_CACHES with the instruction bit) since the
	 * code was written. */
	int		icache_valid;
	uint64_t	icache_va;
	uint8_t		icache[sizeof(nvrm_fake_store_const_code)];
	nvrm_fake_chan_counts_t counts;
	nvrm_bclient	*bc;		/* the client it belongs to (the fake's own record) */
	int		fail_submit;	/* NVRM_FAKE_FAIL=submit: the doorbell faults the channel */
	int		stall;	/* the second doorbell of this channel does not
				 * start the engine */
};

extern pthread_mutex_t nvrm_fake_chan_lock;
extern pthread_cond_t nvrm_fake_chan_cond;
extern nvrm_bchan *nvrm_fake_chan_list;
extern unsigned nvrm_fake_chan_next_index;
extern int nvrm_fake_chan_is_manual;
extern int nvrm_fake_chan_is_lag;
extern uint32_t nvrm_fake_chan_compute_cls;
extern unsigned nvrm_fake_chan_read_fails;
extern int nvrm_fake_chan_quiesce_fails;
extern uint64_t nvrm_fake_chan_progress_count;

void	nvrm_fake_chan_progress(void);
void	nvrm_fake_chan_raise_fault(nvrm_bchan *b, uint32_t code);
/* The local memory area the profile's own warps, SMs and TPCs need for a thread's
 * bytes (0 when the profile gives one of them as 0). */
int	nvrm_fake_chan_lmem_size(nvrm_bchan *b, uint32_t per_thread,
	    nvrm_lmem_size *sz);
int	nvrm_fake_chan_gpu_read(nvrm_bchan *b, uint64_t va, void *buf,
	    size_t len);
int	nvrm_fake_chan_gpu_write(nvrm_bchan *b, uint64_t va,
	    const void *buf, size_t len);
int	nvrm_fake_chan_host_method(nvrm_bchan *b, unsigned subch,
	    unsigned off, uint32_t data);
int	nvrm_fake_chan_copy_method(nvrm_bchan *b, unsigned off, uint32_t data);
int	nvrm_fake_chan_compute_method(nvrm_bchan *b, unsigned off,
	    uint32_t data);
int	nvrm_fake_chan_run_entries(nvrm_bchan *b, unsigned max_entries);
void	nvrm_fake_chan_run_auto(void);

#endif
