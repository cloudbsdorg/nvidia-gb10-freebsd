/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed_handover.c - the registrations of a new GPU in order, with
 *   the page-directory handover verified between the VA space and the
 *   channel.  See nvrm_managed_priv.h for the order.
 */
#include <stdlib.h>

#include "nvrm_managed_priv.h"

/* The registrations of a new GPU, in order; a failure leaves the caller to
 * release what state says was done. */
static int
handover_steps(nvrm_managed *m, nvrm_managed_gpu *g)
{
	nvrm_managed_snap *snap;
	char d[NVRM_MANAGED_MSG];
	int rc;

	d[0] = '\0';
	snap = nvrm_managed_snap_take(g->cl);
	if (snap == NULL)
		return (nvrm_managed_fail(m, NVRM_E_NOMEM, "out of memory"));
	if (nvrm_managed_snap_busy(snap)) {
		nvrm_managed_snap_free(snap);
		return (nvrm_managed_fail(m, NVRM_E_BUSY, "the client's "
		    "channels must be idle while its page directory is "
		    "handed over"));
	}
	rc = m->ops->gpu_register(m->b, &g->g, d, sizeof(d));
	if (rc != NVRM_OK) {
		nvrm_managed_snap_free(snap);
		return (nvrm_managed_step_fail(m, rc, "UVM_REGISTER_GPU", d));
	}
	g->state = NVRM_MG_GPU;
	rc = m->ops->vaspace_register(m->b, &g->g, d, sizeof(d));
	if (rc != NVRM_OK) {
		nvrm_managed_snap_free(snap);
		return (nvrm_managed_step_fail(m, rc,
		    "UVM_REGISTER_GPU_VASPACE", d));
	}
	g->state = NVRM_MG_VASPACE;
	rc = nvrm_managed_snap_same(snap, d, sizeof(d));
	nvrm_managed_snap_free(snap);
	if (rc != NVRM_OK)
		return (nvrm_managed_step_fail(m, rc, "the handover "
		    "changed the client's objects (a driver fault)", d));
	g->state = NVRM_MG_READY;
	return (NVRM_OK);
}

int
nvrm_managed_gpu_steps(nvrm_managed *m, nvrm_managed_gpu *g, nvrm_chan *ch)
{
	int rc;

	/* the client's lock is held from the snapshot to the comparison: its
	 * objects cannot be made or freed in between */
	lock_client(g->cl);
	rc = handover_steps(m, g);
	unlock_client(g->cl);
	if (rc == NVRM_OK && ch != NULL)
		rc = nvrm_managed_chan_add(m, g, ch);
	return (rc);
}
