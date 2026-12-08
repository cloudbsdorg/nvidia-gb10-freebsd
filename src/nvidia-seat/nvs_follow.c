/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_follow.c - the rule of the seat daemon: the grant follows the active
 * session (Track #2730).
 *
 * See nvs_follow.h for what the rule is.
 */
#include <string.h>

#include "nvs_follow.h"

/* The credential a grant names: a user and, when it has one, a group.  The
 * gid of a credential without a group means nothing.
 */
struct nvs_credential {
	unsigned int	uid;
	unsigned int	gid;
	int		have_gid;
};

/* The credential of a session. */
static void
nvs_session_credential(const struct nvs_session *session,
    struct nvs_credential *out)
{
	out->uid = session->uid;
	out->gid = session->gid;
	out->have_gid = session->have_gid;
}

/* The credential a grant names. */
static void
nvs_grant_credential(const struct nvs_grant_state *grant,
    struct nvs_credential *out)
{
	out->uid = grant->uid;
	out->gid = grant->gid;
	out->have_gid = grant->have_gid;
}

/* Are these the same credential? */
static int
nvs_credential_equal(const struct nvs_credential *a,
    const struct nvs_credential *b)
{
	if (a->uid != b->uid)
		return (0);
	if (a->have_gid != b->have_gid)
		return (0);
	if (a->have_gid && a->gid != b->gid)
		return (0);
	return (1);
}

/* The same credential?  The grant names a credential, so two sessions of the
 * same user with the same group are one grant, and a session that changes
 * its group is a different grant.
 */
static int
nvs_follow_same_credential(const struct nvs_grant_state *cur,
    const struct nvs_session *active)
{
	struct nvs_credential a;
	struct nvs_credential b;

	nvs_grant_credential(cur, &a);
	nvs_session_credential(active, &b);
	return (nvs_credential_equal(&a, &b));
}

/* A revoke action: the display is the seat daemon's alone again. */
static void
nvs_action_revoke(struct nvs_action *a)
{
	memset(a, 0, sizeof(*a));
	a->kind = NVS_ACTION_REVOKE;
}

void
nvs_follow_decide(const struct nvs_grant_state *cur,
    const struct nvs_session *active, struct nvs_follow_plan *plan)
{
	struct nvs_action *a;

	plan->n = 0;

	/* Nobody is in front: the display is the seat daemon's alone again. */
	if (active == NULL) {
		if (cur->have_grant) {
			a = &plan->actions[plan->n++];
			nvs_action_revoke(a);
		}
		return;
	}

	/* The grant is already where it belongs: leave it alone.  A revoke and
	 * a grant of the same user would cost a black frame and a modeset for
	 * nothing.
	 */
	if (cur->have_grant && nvs_follow_same_credential(cur, active))
		return;

	/* The grant moves: the old one goes first, so the driver releases the
	 * display at once, and the new one comes after it.
	 */
	if (cur->have_grant) {
		a = &plan->actions[plan->n++];
		nvs_action_revoke(a);
	}
	a = &plan->actions[plan->n++];
	memset(a, 0, sizeof(*a));
	a->kind = NVS_ACTION_GRANT;
	a->uid = active->uid;
	a->have_gid = active->have_gid;
	/* A session without a group grants the user alone: the group of the
	 * session is not carried into the grant.
	 */
	a->gid = active->have_gid ? active->gid : 0;
}

int
nvs_follow_changes(const struct nvs_grant_state *cur,
    const struct nvs_follow_plan *plan)
{
	struct nvs_grant_state next;
	struct nvs_credential a;
	struct nvs_credential b;

	/* One source of truth: the plan changes the grant when carrying it
	 * out changes the grant.  The grant in force is the one that counts:
	 * a plan that revokes it changes it.
	 */
	nvs_follow_apply(cur, plan, &next);
	if (cur->have_grant != next.have_grant)
		return (1);
	/* No grant in force: there is no credential to compare, so nothing
	 * about the credential of a grant that does not exist can change.
	 */
	if (!cur->have_grant)
		return (0);
	nvs_grant_credential(cur, &a);
	nvs_grant_credential(&next, &b);
	return (!nvs_credential_equal(&a, &b));
}

void
nvs_follow_apply(const struct nvs_grant_state *cur,
    const struct nvs_follow_plan *plan, struct nvs_grant_state *out)
{
	unsigned int i;

	*out = *cur;

	/* A plan holds at most two actions.  A plan that claims more is not
	 * one of ours, and none of it is carried out.
	 */
	if (plan->n > NVS_ACTIONS_MAX)
		return;

	for (i = 0; i < plan->n; i++) {
		const struct nvs_action *a = &plan->actions[i];

		switch (a->kind) {
		case NVS_ACTION_REVOKE:
			out->have_grant = 0;
			out->uid = 0;
			out->gid = 0;
			out->have_gid = 0;
			break;
		case NVS_ACTION_GRANT:
			out->have_grant = 1;
			out->uid = a->uid;
			out->have_gid = a->have_gid;
			/* A grant without a group names the user alone: the group
			 * of the action means nothing.
			 */
			out->gid = a->have_gid ? a->gid : 0;
			break;
		case NVS_ACTION_NONE:
			/* Nothing to do: the grant stays where it is.  A plan
			 * that says nothing must never hand the display to a
			 * credential nobody asked for.
			 */
			break;
		}
	}
}
