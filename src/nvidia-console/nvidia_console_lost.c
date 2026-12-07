/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_lost.h"

/*
 * The work that was never set up (the provider did not start) owes nothing.
 * The state is ready only when both the ops and their context are there: a
 * half-published state (the ops without the context) would be called with a
 * context that is not there.
 */
static int
ncp_lost_ready(struct ncp_lost *lost)
{

	return (lost != NULL && lost->ops != NULL && lost->ctx != NULL);
}

int
ncp_lost_kind_valid(enum ncp_lost_kind kind)
{

	return ((int)kind >= 0 && (int)kind < (int)NCP_LOST_KINDS);
}

void
ncp_lost_note(struct ncp_lost *lost, enum ncp_lost_kind kind)
{

	if (!ncp_lost_ready(lost) || !ncp_lost_kind_valid(kind))
		return;
	lost->ops->owe(lost->ctx, kind);
}

int
ncp_lost_owed(struct ncp_lost *lost, enum ncp_lost_kind kind)
{

	if (!ncp_lost_ready(lost) || !ncp_lost_kind_valid(kind))
		return (0);
	return (lost->ops->peek(lost->ctx, kind));
}

enum ncp_lost_result
ncp_lost_hand_off(struct ncp_lost *lost, enum ncp_lost_kind kind,
    int (*submit)(void *ctx, void *work), void *ctx, void *work)
{

	if (!ncp_lost_ready(lost) || !ncp_lost_kind_valid(kind))
		return (NCP_LOST_NOT_OWED);
	if (!lost->ops->take(lost->ctx, kind))
		return (NCP_LOST_NOT_OWED);
	if (submit(ctx, work) == 0)
		return (NCP_LOST_HANDED_OFF);
	/* The gate refused the work: it is still owed. */
	lost->ops->owe(lost->ctx, kind);
	return (NCP_LOST_REFUSED);
}

unsigned int
ncp_replay_lost(struct ncp_lost *lost, int have_device, unsigned int yielded,
    int (*submit)(void *ctx, void *work), void *ctx, void *rescan_work,
    void *reclaim_work)
{
	unsigned int plan, refused;

	plan = ncp_replay_plan(have_device, yielded,
	    ncp_lost_owed(lost, NCP_LOST_RESCAN),
	    ncp_lost_owed(lost, NCP_LOST_RECLAIM));
	refused = 0;
	if ((plan & NCP_REPLAY_RESCAN) != 0 &&
	    ncp_lost_hand_off(lost, NCP_LOST_RESCAN, submit, ctx, rescan_work) ==
	    NCP_LOST_REFUSED)
		refused |= NCP_REPLAY_RESCAN;
	if ((plan & NCP_REPLAY_RECLAIM) != 0 &&
	    ncp_lost_hand_off(lost, NCP_LOST_RECLAIM, submit, ctx, reclaim_work) ==
	    NCP_LOST_REFUSED)
		refused |= NCP_REPLAY_RECLAIM;
	return (refused);
}
