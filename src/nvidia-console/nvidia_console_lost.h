/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _NVIDIA_CONSOLE_LOST_H_
#define _NVIDIA_CONSOLE_LOST_H_

#include "nvidia_console_policy.h"

/*
 * The work a GPU owes.  A display event that the unload gate refused, that
 * was skipped while the gate was closed, or that was deferred while a
 * client held NVKMS is lost, and the flag says so.  The flag is cleared
 * only when the gate takes the work: a refused hand-off leaves it set, so
 * the next refused unload replays the work.  Clearing it before the submit
 * (the old order) lost the work for good, and the outputs stayed parked.
 */

/*
 * The work a GPU owes.  The count is the last member, so the array of the
 * flags grows with the kinds and a kind cannot be pointed past the array:
 * the shared entry points refuse a kind that is not one of them.
 */
enum ncp_lost_kind {
	NCP_LOST_RESCAN,
	NCP_LOST_RECLAIM,
	NCP_LOST_KINDS		/* the count: not a kind */
};

/* What a hand-off to the gate did. */
enum ncp_lost_result {
	NCP_LOST_NOT_OWED,	/* the GPU owes no such work */
	NCP_LOST_HANDED_OFF,	/* the gate took the work */
	NCP_LOST_REFUSED	/* the gate refused it: the work is still owed */
};

/*
 * The flags live in the struct, one per kind, so the kernel's atomic flags
 * and the test's plain integers are the same place.  The ops are the
 * caller's: peek says whether the work is owed, take claims it and clears
 * the flag, and owe records that the work is owed (it was lost, or a
 * refused hand-off left it owed).
 */
struct ncp_lost_ops {
	int	(*peek)(void *ctx, enum ncp_lost_kind kind);
	int	(*take)(void *ctx, enum ncp_lost_kind kind);
	void	(*owe)(void *ctx, enum ncp_lost_kind kind);
};

struct ncp_lost {
	const struct ncp_lost_ops *ops;
	void *ctx;
	int flags[NCP_LOST_KINDS];
};

/* Whether the kind names a flag: the count is not a kind. */
int ncp_lost_kind_valid(enum ncp_lost_kind kind);

/* Note the work that was lost: the gate refused it, or it was deferred. */
void ncp_lost_note(struct ncp_lost *lost, enum ncp_lost_kind kind);

/* Whether the work is owed. */
int ncp_lost_owed(struct ncp_lost *lost, enum ncp_lost_kind kind);

/*
 * Hand the owed work to the gate.  The flag is claimed first and restored
 * when the gate refuses the work, so the work stays owed and the next
 * refused unload replays it.
 */
enum ncp_lost_result ncp_lost_hand_off(struct ncp_lost *lost,
    enum ncp_lost_kind kind, int (*submit)(void *ctx, void *work), void *ctx,
    void *work);

/*
 * The replay of a refused unload for one GPU: the work that was lost is
 * planned (ncp_replay_plan) and handed to the gate.  The plan bits the
 * gate refused come back (zero when it took everything); a refused
 * hand-off leaves the work owed, so a later refusal offers it again.
 */
unsigned int ncp_replay_lost(struct ncp_lost *lost, int have_device,
    unsigned int yielded, int (*submit)(void *ctx, void *work), void *ctx,
    void *rescan_work, void *reclaim_work);

#endif
