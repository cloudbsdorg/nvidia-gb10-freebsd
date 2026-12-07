/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_seat_glue.h - the seat policy of nvidia-modeset.ko (Track #2375).
 *
 * The display belongs to the seat.  /dev/nvidia-modeset is 0660 root:video
 * like the other RM nodes, so the group decides who may open it, and this
 * check decides who may take the display; the seat daemon keeps its file open and
 * stays the owner of the display, and it grants the display to the session
 * user while a session runs (a user-space client may then take modeset
 * ownership) and revokes the grant when the session ends.  This file holds
 * the state of that grant, the ioctl that changes it and the sysctls that
 * report it.
 *
 * The rule itself is in nv_seat_policy.h, which has no kernel header, so
 * the same code is compiled into the module and into the user-space test
 * (tests/seat_policy_test.sh).
 *
 * Locking: the lock is a leaf lock (a default mutex).  It is taken around
 * the policy and the values the sysctls report, and around nothing else:
 * never across an RM call, never while sleeping.  The grab path calls this with the NVKMS lock
 * held, and the seat ioctl calls it without any other lock, so the two
 * never wait for each other.
 */
#ifndef _NV_SEAT_GLUE_H_
#define _NV_SEAT_GLUE_H_

#include <sys/errno.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/types.h>

#include "nvkms-ioctl.h"
#include "nv_seat_policy.h"
#include "nv_version_sysctl.h"

/* The state of the seat. */
static struct mtx nv_seat_lock;
static struct nv_seat_policy nv_seat_policy;

/*
 * The epoch of the grant: it moves on every grant and every revoke, under the
 * lock.  A revoke notice carries the epoch of its revoke, so a module that
 * took the display later can tell that the notice is not about its session.
 */
static unsigned int nv_seat_epoch;

/* The values the sysctls report. */
static int nv_seat_leaf_granted;
static int nv_seat_leaf_grant_uid = -1;
static int nv_seat_leaf_grant_gid = -1;
static char nv_seat_leaf_policy[] = NV_SEAT_POLICY_NAME;

/*
 * Copy the policy into the values the sysctls report.  The caller holds
 * the lock.
 */
static void
nv_seat_publish(void)
{
	nv_seat_leaf_granted = nv_seat_policy.have_grant ? 1 : 0;
	nv_seat_leaf_grant_uid = nv_seat_policy.have_grant ?
	    (int)nv_seat_policy.grant_uid : -1;
	nv_seat_leaf_grant_gid = (nv_seat_policy.have_grant &&
	    nv_seat_policy.have_grant_gid) ? (int)nv_seat_policy.grant_gid : -1;
}

/*
 * May this caller take the display?  is_kernel_client is set for the
 * kernel-space clients, uid and gid are the credential of the caller that
 * asks for the display.
 */
static int
nv_seat_grab_allowed(int is_kernel_client, unsigned int uid, unsigned int gid)
{
	int allowed;

	mtx_lock(&nv_seat_lock);
	allowed = nv_seat_policy_may_grab(&nv_seat_policy, is_kernel_client,
	    uid, gid);
	mtx_unlock(&nv_seat_lock);

	return allowed;
}

/* The epoch of the grant now (see nv_seat_epoch). */
static unsigned int
nv_seat_epoch_get(void)
{
	unsigned int epoch;

	mtx_lock(&nv_seat_lock);
	epoch = nv_seat_epoch;
	mtx_unlock(&nv_seat_lock);

	return epoch;
}

/*
 * The seat control ioctl.  Only the seat daemon (root) may change the
 * policy: it grants the display to the session user and revokes the grant
 * when the session ends.  A grant to nobody, or to a uid that does not fit
 * the reported value, is refused; so is an operation nobody knows.
 */
static int
nv_seat_ioctl(struct NvKmsCbsdSeatParams *params, unsigned int caller_uid)
{
	if (caller_uid != NV_SEAT_OWNER_UID)
		return (EPERM);

	switch (params->op) {
	case NVKMS_CBSD_SEAT_GRANT:
		/* An id above the largest reads as negative; -1 is "nobody". */
		if (params->uid > NV_SEAT_ID_MAX)
			return (EINVAL);
		if ((params->flags & NVKMS_CBSD_SEAT_HAS_GID) != 0 &&
		    params->gid > NV_SEAT_ID_MAX)
			return (EINVAL);
		mtx_lock(&nv_seat_lock);
		nv_seat_policy_grant(&nv_seat_policy, params->uid,
		    (params->flags & NVKMS_CBSD_SEAT_HAS_GID) != 0, params->gid);
		nv_seat_epoch++;
		nv_seat_publish();
		mtx_unlock(&nv_seat_lock);
		return (0);
	case NVKMS_CBSD_SEAT_REVOKE:
		mtx_lock(&nv_seat_lock);
		nv_seat_policy_revoke(&nv_seat_policy);
		nv_seat_epoch++;
		nv_seat_publish();
		mtx_unlock(&nv_seat_lock);
		return (0);
	default:
		return (EINVAL);
	}
}

/*
 * The lock and the policy.  They exist before /dev/nvidia-modeset is
 * created, so the node can never be opened before its lock is there.
 */
static void
nv_seat_init(void)
{
	mtx_init(&nv_seat_lock, "nv-seat", NULL, MTX_DEF);
	nv_seat_policy_init(&nv_seat_policy);
	nv_seat_publish();
}

/* Drop the grant and the lock, after the node is gone. */
static void
nv_seat_exit(void)
{
	mtx_lock(&nv_seat_lock);
	nv_seat_policy_revoke(&nv_seat_policy);
	nv_seat_publish();
	mtx_unlock(&nv_seat_lock);
	mtx_destroy(&nv_seat_lock);
}

/*
 * The sysctls that report the policy.  They live under hw.nvidiamodeset,
 * the node the version sysctls own; the leaves join that node's context,
 * so one owner frees the node and every leaf under it.  The sysctls are
 * informational: when the version node is not there the module loads
 * without them, and there is nothing to remove at unload.
 */
static void
nv_seat_sysctl_init(void)
{
	struct sysctl_ctx_list *ctx;
	struct sysctl_oid *parent;

	ctx = nv_version_sysctl_modeset_ctx();
	parent = nv_version_sysctl_modeset_node();
	if (parent == NULL)
		return;

	SYSCTL_ADD_STRING(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "seat_policy", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_DYN,
	    nv_seat_leaf_policy, 0, "NVIDIA display ownership policy");
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "seat_granted", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_seat_leaf_granted, 0,
	    "1 while the seat daemon has granted the display to a session");
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "seat_grant_uid", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_seat_leaf_grant_uid, 0,
	    "the uid the seat daemon granted the display to, -1 when none");
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "seat_grant_gid", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_seat_leaf_grant_gid, 0,
	    "the gid the seat daemon granted the display to, -1 when none");
}

#endif /* _NV_SEAT_GLUE_H_ */
