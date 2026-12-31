/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_ctl.c - the fake memory model's state and its test controls.
 */

#include <stdint.h>
#include <string.h>

#include "nvrm_fake_mem_priv.h"

struct fake_mem_state nvrm_fake_mem_st = {
	.next_serial = 1,
	.next_wrapper = 1,
};

void
nvrm_fake_mem_fail(int op, unsigned nth)
{
	if (op > 0 && op < NVRM_FAKE_OP__COUNT)
		nvrm_fake_mem_st.fail_nth[op] = nth;
}

void
nvrm_fake_mem_fail_clear(void)
{
	memset(nvrm_fake_mem_st.fail_nth, 0, sizeof(nvrm_fake_mem_st.fail_nth));
}

void
nvrm_fake_mem_host_page(uint64_t bytes)
{
	nvrm_fake_mem_st.host_page = bytes;
}

/* The fake places the next VA reservation at this address (0: the address
 * the core picked). */
void
nvrm_fake_mem_va_place(uint64_t addr)
{
	nvrm_fake_mem_st.va_place_at = addr;
	nvrm_fake_mem_st.va_place_fixed = 0;
}

/* As nvrm_fake_mem_va_place, and the fake places a request for a fixed
 * address there too: an RM that does not keep the address it was asked for. */
void
nvrm_fake_mem_va_place_fixed(uint64_t addr)
{
	nvrm_fake_mem_st.va_place_at = addr;
	nvrm_fake_mem_st.va_place_fixed = addr != 0;
}

/* 1 when this call of the operation is to fail. */
int
nvrm_fake_mem_injected(int op)
{
	if (nvrm_fake_mem_st.fail_nth[op] == 0 ||
	    --nvrm_fake_mem_st.fail_nth[op] != 0)
		return (0);
	return (1);
}

/* ---- test controls --------------------------------------------------------- */

void
nvrm_fake_mem_stats_get(nvrm_fake_mem_stats *st)
{
	const fake_dev *d;

	memset(st, 0, sizeof(*st));
	st->clients = nvrm_fake_mem_st.live_clients;
	st->objects = nvrm_fake_mem_st.live_objects;
	nvrm_fake_mem_lock();
	st->reservations = nvrm_fake_mem_st.live_res;
	st->gpu_maps = nvrm_fake_mem_st.live_maps;
	nvrm_fake_mem_unlock();
	st->traps = nvrm_fake_mem_st.n_traps;
	st->checked = nvrm_fake_mem_st.n_checked;
	for (d = nvrm_fake_mem_st.devs; d != NULL; d = d->next) {
		if (d->region[0] != NULL) {
			st->vram_free += nvrm_va_free_bytes(d->region[0]);
			st->vram_extents += nvrm_va_extents(d->region[0]);
		}
		st->sys_free += nvrm_va_free_bytes(d->region[1]);
		st->sys_extents += nvrm_va_extents(d->region[1]);
	}
}

void
nvrm_fake_mem_test_stats_get(nvrm_fake_mem_test_stats *st)
{
	nvrm_fake_mem_stats_get(&st->base);
	st->leaked_objects = nvrm_fake_mem_st.leaked_objects;
}

/* Hold a reference on the wrapper's object that nothing will release: the
 * leak the last-close sweep exists to find. */
void
nvrm_fake_mem_test_leak_ref(nvrm_bmem *m)
{
	m->o->refs++;
}
