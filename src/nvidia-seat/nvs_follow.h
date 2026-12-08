/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_follow.h - the rule of the seat daemon: the grant follows the active
 * session (Track #2730).
 *
 * The driver grants the display to one credential at a time and moves the
 * grant with an epoch (driver/core/seat/nv_seat_glue.h).  The daemon decides
 * *whose* credential that is: the one of the session that is in front on the
 * seat.  A session that is not in front is never granted, and when the
 * session in front changes the grant moves with it: the old grant is revoked
 * first (the driver releases the display at once) and the new one is granted
 * after it.
 *
 * Pure logic: no header of the system, no I/O.  The file is compiled into the
 * seat daemon and into the test (tests/seat_follow_test.sh), so the rule the
 * daemon runs is the rule the test drives.
 */
#ifndef _NVS_FOLLOW_H_
#define _NVS_FOLLOW_H_

/* The longest name a session carries ("session 3", "vt3", ...). */
#define NVS_SESSION_ID_MAX	64

/* The session that is in front on the seat.  The id and the vt name the
 * session for the log of the daemon; the rule reads the credential only, so
 * two sessions of the same user are one grant.
 */
struct nvs_session {
	char		id[NVS_SESSION_ID_MAX];	/* the name of the session */
	unsigned int	uid;			/* the user it belongs to */
	unsigned int	gid;			/* the group, when it has one */
	int		have_gid;
	int		vt;			/* the VT, -1 when it names none */
};

/* The grant in force. */
struct nvs_grant_state {
	int		have_grant;
	unsigned int	uid;
	unsigned int	gid;
	int		have_gid;
};

/* What the daemon does with the grant.  NVS_ACTION_NONE is the zero value of
 * the kind: an action that nobody filled in says nothing to do.
 */
enum nvs_action_kind {
	NVS_ACTION_NONE = 0,	/* nothing to do */
	NVS_ACTION_REVOKE,	/* the grant is over */
	NVS_ACTION_GRANT	/* the grant is for another credential */
};

struct nvs_action {
	enum nvs_action_kind	kind;
	unsigned int		uid;
	unsigned int		gid;
	int			have_gid;
};

/* A plan holds at most a revoke and a grant.  A plan that has nothing to do
 * is empty.
 */
#define NVS_ACTIONS_MAX	2

struct nvs_follow_plan {
	unsigned int		n;
	struct nvs_action	actions[NVS_ACTIONS_MAX];
};

/*
 * The rule.  cur is the grant in force, active is the session in front (NULL
 * when nobody is).  The plan says what to do, in order: a revoke first, a
 * grant second.  A plan that has nothing to do is empty: the grant is
 * already where it belongs, and a session that keeps the front keeps its
 * grant, so the daemon does not revoke and grant the same user for nothing.
 */
void nvs_follow_decide(const struct nvs_grant_state *cur,
    const struct nvs_session *active, struct nvs_follow_plan *plan);

/*
 * Does carrying the plan out change the grant in force?  The grant in force
 * is the one that counts: a plan that revokes it changes it.  A plan that
 * revokes the grant and grants it again ends where it started, and then it
 * changes nothing.
 */
int nvs_follow_changes(const struct nvs_grant_state *cur,
    const struct nvs_follow_plan *plan);

/* The grant state after the plan was carried out.  cur and out may be the
 * same object: the state is read before it is written.
 */
void nvs_follow_apply(const struct nvs_grant_state *cur,
    const struct nvs_follow_plan *plan, struct nvs_grant_state *out);

#endif /* _NVS_FOLLOW_H_ */
