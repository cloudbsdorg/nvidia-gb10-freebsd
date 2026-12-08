/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_follow_rule_harness.c - the rule of the seat daemon on its own
 * (Track #2730): the grant follows the session in front.
 *
 * The rule (src/nvidia-seat/nvs_follow.c) is pure logic: it reads the grant
 * in force and the session that is in front and says what to do.  This
 * harness drives it directly, so the decision is checked on its own and not
 * only through the daemon that carries it out.
 */
#include <stdio.h>
#include <string.h>

#include "nvs_follow.h"

static int failures;
static int checks;

/* The case that runs now: a failure names it. */
static const char *current_case = "";

#define CHECK(cond, msg) do {						\
	checks++;							\
	if (!(cond)) {							\
		printf("FAIL %s: %s\n", current_case, (msg));		\
		failures++;						\
	}								\
} while (0)

#define CHECKF(cond, fmt, ...) do {					\
	checks++;							\
	if (!(cond)) {							\
		printf("FAIL %s: " fmt "\n", current_case, __VA_ARGS__);	\
		failures++;						\
	}								\
} while (0)

/* The session in front: uid 1001, gid 1001, session "3", vt 3. */
static void
session(struct nvs_session *out, unsigned int uid, unsigned int gid,
    int have_gid, const char *id)
{
	memset(out, 0, sizeof(*out));
	out->uid = uid;
	out->gid = gid;
	out->have_gid = have_gid;
	out->vt = 3;
	snprintf(out->id, sizeof(out->id), "%s", id);
}

/* The grant in force. */
static void
grant(struct nvs_grant_state *out, int have, unsigned int uid,
    unsigned int gid, int have_gid)
{
	memset(out, 0, sizeof(*out));
	out->have_grant = have;
	out->uid = uid;
	out->gid = gid;
	out->have_gid = have_gid;
}

/* The plan has nothing to do: it is empty. */
static void
check_none(const struct nvs_follow_plan *plan)
{
	CHECKF(plan->n == 0, "a plan of %u actions where none was expected",
	    plan->n);
}

/* The grant stays where it is: the plan says nothing to do. */
static void
check_keeps(const struct nvs_grant_state *cur,
    const struct nvs_session *active)
{
	struct nvs_follow_plan plan;

	nvs_follow_decide(cur, active, &plan);
	check_none(&plan);
	CHECK(!nvs_follow_changes(cur, &plan),
	    "the plan changes the grant but it does not");
}

/* A move: the old grant is revoked first and the new one comes after it. */
static void
check_move(const struct nvs_follow_plan *plan, unsigned int uid)
{
	CHECKF(plan->n == 2, "a plan of %u actions where two were expected",
	    plan->n);
	CHECK(plan->actions[0].kind == NVS_ACTION_REVOKE,
	    "the first action is not a revoke");
	CHECK(plan->actions[1].kind == NVS_ACTION_GRANT,
	    "the second action is not a grant");
	CHECKF(plan->actions[1].uid == uid, "the grant names uid %u",
	    plan->actions[1].uid);
}

/* The plan for a grant in force and a session in front, when the grant has
 * to move.
 */
static void
check_move_of(const struct nvs_grant_state *cur,
    const struct nvs_session *active, unsigned int uid)
{
	struct nvs_follow_plan plan;

	nvs_follow_decide(cur, active, &plan);
	check_move(&plan, uid);
}

/* Nobody is in front and no grant is in force: nothing to do.  A plan that
 * says nothing to do leaves the grant in force alone: it must never hand
 * the display to a credential nobody asked for.
 */
static void
case_empty(void)
{
	struct nvs_grant_state cur;
	struct nvs_grant_state next;
	struct nvs_follow_plan plan;

	grant(&cur, 0, 0, 0, 0);
	nvs_follow_decide(&cur, NULL, &plan);
	check_none(&plan);
	CHECK(!nvs_follow_changes(&cur, &plan),
	    "the plan changes the grant but it does not");

	/* An empty plan leaves the grant in force alone. */
	grant(&next, 1, 0xdead, 0xdead, 1);
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.uid == 0, "the grant names uid %u after an empty plan",
	    next.uid);

	/* And so does a plan that holds the action that says nothing to do. */
	grant(&cur, 1, 1001, 1001, 1);
	memset(&plan, 0, sizeof(plan));
	plan.n = 1;
	plan.actions[0].kind = NVS_ACTION_NONE;
	grant(&next, 1, 0xdead, 0xdead, 1);
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.uid == 1001, "the grant names uid %u after a plan that "
	    "does nothing", next.uid);
	CHECK(!nvs_follow_changes(&cur, &plan),
	    "the plan says it changes the grant but it does not");
}

/* A session is in front and no grant is in force: the session is granted. */
static void
case_grant(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;
	struct nvs_follow_plan plan;

	grant(&cur, 0, 0, 0, 0);
	session(&active, 1001, 1001, 1, "3");
	nvs_follow_decide(&cur, &active, &plan);
	CHECKF(plan.n == 1, "a plan of %u actions where one was expected",
	    plan.n);
	CHECK(plan.actions[0].kind == NVS_ACTION_GRANT,
	    "the action is not a grant");
	CHECKF(plan.actions[0].uid == 1001, "the grant names uid %u",
	    plan.actions[0].uid);
	CHECK(plan.actions[0].have_gid, "the grant names no group");
	CHECKF(plan.actions[0].gid == 1001, "the grant names gid %u",
	    plan.actions[0].gid);
	CHECK(nvs_follow_changes(&cur, &plan),
	    "the plan does not change the grant but it does");
}

/* A session without a group: the grant names the user alone. */
static void
case_grant_without_group(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;
	struct nvs_follow_plan plan;

	grant(&cur, 0, 0, 0, 0);
	session(&active, 1001, 55, 0, "3");
	nvs_follow_decide(&cur, &active, &plan);
	CHECKF(plan.n == 1, "a plan of %u actions where one was expected",
	    plan.n);
	CHECK(plan.actions[0].kind == NVS_ACTION_GRANT,
	    "the action is not a grant");
	CHECK(!plan.actions[0].have_gid, "the grant names a group");
	CHECKF(plan.actions[0].gid == 0, "the grant names gid %u where the "
	    "session has none", plan.actions[0].gid);
}

/* The grant is in force and nobody is in front: the grant is over. */
static void
case_revoke(void)
{
	struct nvs_grant_state cur;
	struct nvs_follow_plan plan;

	grant(&cur, 1, 1001, 1001, 1);
	nvs_follow_decide(&cur, NULL, &plan);
	CHECKF(plan.n == 1, "a plan of %u actions where one was expected",
	    plan.n);
	CHECK(plan.actions[0].kind == NVS_ACTION_REVOKE,
	    "the action is not a revoke");
	CHECK(nvs_follow_changes(&cur, &plan),
	    "the plan does not change the grant but it revokes it");
}

/* The front moves to another user: the old grant goes first, the new one
 * comes after it.
 */
static void
case_move(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;

	grant(&cur, 1, 1001, 1001, 1);
	session(&active, 1002, 1002, 1, "4");
	check_move_of(&cur, &active, 1002);
}

/* The grant is already with the session in front: it stays there.  Another
 * session of the same user is the same credential, so it stays as well.
 */
static void
case_keeps(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;

	grant(&cur, 1, 1001, 1001, 1);
	session(&active, 1001, 1001, 1, "3");
	check_keeps(&cur, &active);
	session(&active, 1001, 1001, 1, "4");
	check_keeps(&cur, &active);
}

/* The session in front changes its group: the credential is not the same, so
 * the grant moves.
 */
static void
case_other_group(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;

	grant(&cur, 1, 1001, 1001, 1);
	session(&active, 1001, 1002, 1, "4");
	check_move_of(&cur, &active, 1001);
}

/* The group of the session comes and goes: the credential is not the same
 * either way, so the grant moves.
 */
static void
case_group_dropped(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;

	grant(&cur, 1, 1001, 1001, 1);
	session(&active, 1001, 0, 0, "4");
	check_move_of(&cur, &active, 1001);
	grant(&cur, 1, 1001, 0, 0);
	session(&active, 1001, 1001, 1, "4");
	check_move_of(&cur, &active, 1001);
}


/* Neither the grant nor the session names a group: the credential is the
 * same, so the grant stays.  A grant without a group that holds one anyway
 * means the same: the group of a grant that names no group means nothing.
 */
static void
case_keeps_without_group(void)
{
	struct nvs_grant_state cur;
	struct nvs_session active;

	grant(&cur, 1, 1001, 0, 0);
	session(&active, 1001, 0, 0, "3");
	check_keeps(&cur, &active);
	grant(&cur, 1, 1001, 7, 0);
	session(&active, 1001, 0, 0, "3");
	check_keeps(&cur, &active);
}

/* A plan that claims more actions than it can hold is not one of ours:
 * none of it is carried out, and the grant in force stays.
 */
static void
case_too_many(void)
{
	struct nvs_grant_state cur;
	struct nvs_grant_state next;
	struct nvs_follow_plan plan;

	grant(&cur, 1, 1001, 1001, 1);
	memset(&plan, 0, sizeof(plan));
	plan.n = 3;
	plan.actions[0].kind = NVS_ACTION_REVOKE;
	plan.actions[1].kind = NVS_ACTION_GRANT;
	plan.actions[1].uid = 1002;
	/* The state starts at something else, so the test does not read what
	 * the stack happened to hold.
	 */
	grant(&next, 1, 0xdead, 0xdead, 1);
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.have_grant, "the grant is gone after a plan that is not "
	    "ours, uid %u", next.uid);
	CHECKF(next.uid == 1001, "the grant names uid %u after a plan that "
	    "is not ours", next.uid);
}

/* A plan that revokes the grant and grants it again ends where it started:
 * it changes nothing.
 */
static void
case_roundtrip(void)
{
	struct nvs_grant_state cur;
	struct nvs_grant_state next;
	struct nvs_follow_plan plan;

	grant(&cur, 1, 1001, 1001, 1);
	memset(&plan, 0, sizeof(plan));
	plan.n = 2;
	plan.actions[0].kind = NVS_ACTION_REVOKE;
	plan.actions[1].kind = NVS_ACTION_GRANT;
	plan.actions[1].uid = 1001;
	plan.actions[1].gid = 1001;
	plan.actions[1].have_gid = 1;
	CHECK(!nvs_follow_changes(&cur, &plan),
	    "the plan changes the grant but it ends where it started");
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.uid == 1001, "the grant names uid %u after the plan",
	    next.uid);
}

/* A grant that names a group it does not have: the grant in force names the
 * user alone.
 */
static void
case_grant_group_without_group(void)
{
	struct nvs_grant_state cur;
	struct nvs_grant_state next;
	struct nvs_follow_plan plan;

	grant(&cur, 0, 0, 0, 0);
	memset(&plan, 0, sizeof(plan));
	plan.n = 1;
	plan.actions[0].kind = NVS_ACTION_GRANT;
	plan.actions[0].uid = 1001;
	plan.actions[0].gid = 5;
	plan.actions[0].have_gid = 0;
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.uid == 1001, "the grant names uid %u after the plan",
	    next.uid);
	CHECKF(next.gid == 0, "the grant names gid %u where it has no group",
	    next.gid);
}

/* No grant in force: the credential of a grant that does not exist cannot
 * change, so a plan that revokes it changes nothing.
 */
static void
case_no_grant(void)
{
	struct nvs_grant_state cur;
	struct nvs_follow_plan plan;

	grant(&cur, 0, 5, 7, 1);
	memset(&plan, 0, sizeof(plan));
	plan.n = 1;
	plan.actions[0].kind = NVS_ACTION_REVOKE;
	CHECK(!nvs_follow_changes(&cur, &plan),
	    "the plan changes the grant but there is no grant");
}

/* The grant in force after the plan was carried out. */
static void
case_apply(void)
{
	struct nvs_grant_state cur;
	struct nvs_grant_state next;
	struct nvs_session active;
	struct nvs_follow_plan plan;

	grant(&cur, 1, 1001, 1001, 1);
	session(&active, 1002, 1002, 1, "4");
	nvs_follow_decide(&cur, &active, &plan);
	nvs_follow_apply(&cur, &plan, &next);
	CHECKF(next.have_grant, "the grant is gone after it moved, uid %u",
	    next.uid);
	CHECKF(next.uid == 1002, "the grant names uid %u after it moved",
	    next.uid);

	/* And after a revoke there is no grant at all. */
	nvs_follow_decide(&next, NULL, &plan);
	nvs_follow_apply(&next, &plan, &next);
	CHECK(!next.have_grant, "the grant is still there after a revoke");
	CHECKF(next.uid == 0, "the grant names uid %u after a revoke",
	    next.uid);
}

/* One case of the harness: what it is called and what it runs. */
struct rule_case {
	const char	*name;
	void		(*run)(void);
};

int
main(void)
{
	static const struct rule_case cases[] = {
		{ "nothing to do", case_empty },
		{ "a session is granted", case_grant },
		{ "a session without a group", case_grant_without_group },
		{ "the grant is revoked", case_revoke },
		{ "the grant moves", case_move },
		{ "the grant stays", case_keeps },
		{ "the session changes its group", case_other_group },
		{ "the group comes and goes", case_group_dropped },
		{ "neither names a group", case_keeps_without_group },
		{ "a plan that is not ours", case_too_many },
		{ "a plan that ends where it started", case_roundtrip },
		{ "the grant after the plan", case_apply },
		{ "no grant in force", case_no_grant },
		{ "a grant that names a group it does not have",
		    case_grant_group_without_group }
	};
	unsigned int i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		current_case = cases[i].name;
		cases[i].run();
	}

	if (failures != 0) {
		printf("%s: %d of %d checks failed\n", __FILE__, failures,
		    checks);
		return (1);
	}
	printf("%s: %d checks passed\n", __FILE__, checks);
	return (0);
}
