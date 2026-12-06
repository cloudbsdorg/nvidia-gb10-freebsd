/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_seat_policy.h - who may take the NVIDIA display (Track #2375).
 *
 * Pure logic, no kernel header: the same file is compiled into
 * nvidia-modeset.ko and into the user-space test
 * (tests/seat_policy_test.sh), so the rule the kernel enforces is the rule
 * the test drives.
 *
 * The display belongs to the seat.  The seat daemon (root) opens
 * /dev/nvidia-modeset, which is 0660 root:video (a video-group user may open
 * it and still takes the display only with a grant), keeps it open and stays
 * the owner of the display.  It grants the display to the session user when
 * a session starts and revokes the grant when the session ends.  Nobody else may take modeset ownership:
 * not before a session, not between two sessions, not after one, and not
 * from another host over ssh.
 *
 * Three kinds of caller exist:
 *
 *   - the seat daemon itself (root), which owns the display at all times;
 *   - the kernel-space clients (the console owner of Track #2448 and the
 *     native DRM module), which NVKMS asks for the display from the kernel
 *     side;
 *   - a user-space client, which may take the display only while the seat
 *     daemon has granted it to that credential.
 *
 * The grant names a uid, and optionally a gid as well.  A caller matches
 * when its uid is the granted uid, or when its primary group is the granted group.
 * A caller inside a jail arrives as no user (NV_SEAT_UID_NONE) and is refused
 * whatever its gid says: ids inside a jail mean nothing to the host.
 * Every other user-space caller is refused, and the refusal happens before
 * any ownership changes, so a stranger cannot make the console owner give
 * the display up either.
 */
#ifndef _NV_SEAT_POLICY_H_
#define _NV_SEAT_POLICY_H_

/* The uid (or gid) that means "nobody". */
#define NV_SEAT_UID_NONE	((unsigned int)-1)
/* The largest user or group id a grant accepts; a larger one reads as negative. */
#define NV_SEAT_ID_MAX		0x7fffffffu

/* The uid of the seat daemon: root. */
#define NV_SEAT_OWNER_UID	((unsigned int)0)

/* The name of the policy in force, reported by the sysctl. */
#define NV_SEAT_POLICY_NAME	"seat-daemon"

struct nv_seat_policy {
	unsigned int	grant_uid;
	unsigned int	grant_gid;
	int		have_grant;
	int		have_grant_gid;
};

/* No grant: the display is the seat daemon's alone. */
static inline void
nv_seat_policy_init(struct nv_seat_policy *p)
{
	p->grant_uid = NV_SEAT_UID_NONE;
	p->grant_gid = NV_SEAT_UID_NONE;
	p->have_grant = 0;
	p->have_grant_gid = 0;
}

/* The seat daemon grants the display to a uid, and to a gid as well when
 * have_gid is set.
 */
static inline void
nv_seat_policy_grant(struct nv_seat_policy *p, unsigned int uid,
    int have_gid, unsigned int gid)
{
	p->grant_uid = uid;
	p->have_grant = 1;
	p->grant_gid = have_gid ? gid : NV_SEAT_UID_NONE;
	p->have_grant_gid = have_gid ? 1 : 0;
}

/* The grant is over: the display is the seat daemon's alone again. */
static inline void
nv_seat_policy_revoke(struct nv_seat_policy *p)
{
	nv_seat_policy_init(p);
}

/*
 * The decision.  is_kernel_client is set for the kernel-space clients, uid
 * and gid are the credential of the caller that asks for the display.
 */
static inline int
nv_seat_policy_may_grab(const struct nv_seat_policy *p, int is_kernel_client,
    unsigned int caller_uid, unsigned int caller_gid)
{
	if (is_kernel_client)
		return 1;
	/* The OS layer passes a jailed caller as no user: it matches nothing. */
	if (caller_uid == NV_SEAT_UID_NONE)
		return 0;
	if (caller_uid == NV_SEAT_OWNER_UID)
		return 1;
	if (!p->have_grant)
		return 0;
	if (caller_uid == p->grant_uid)
		return 1;
	if (p->have_grant_gid && caller_gid == p->grant_gid)
		return 1;
	return 0;
}

#endif /* _NV_SEAT_POLICY_H_ */
