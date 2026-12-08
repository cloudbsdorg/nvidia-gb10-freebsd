/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_follow_harness.c - the user-space harness for the seat daemon
 * (Track #2730): the grant follows the session in front.
 *
 * The daemon (src/nvidia-seat/) is driven here against fakes: a scripted
 * source that says which session is in front and when that changes, and a
 * sink that records what the daemon asked the driver to do.
 *
 * The scenarios are the ones of the ticket: a switch, a logout, two users, a
 * session that dies, rapid switching and a daemon that starts again.  Every
 * scenario runs through every source, because the rule does not depend on
 * where the session came from.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvidia_seat_follow_fake.h"

/* ------------------------------------------------------------------ */
/* the checks							      */
/* ------------------------------------------------------------------ */

static int failures;
static int checks;

/* The scenario that runs now: a failure names it. */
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

/* ------------------------------------------------------------------ */
/* the sessions and the scenarios				      */
/* ------------------------------------------------------------------ */

/* A session the scenarios use. */
struct session {
	const char	*tag;	/* the name the controller gives it */
	unsigned int	uid;
	unsigned int	gid;
	int		have_gid;
	int		vt;
};

/* The sessions the scenarios use.  The name of a session is the one of the
 * controller: the rule does not depend on it.
 */
static const struct session sessions[] = {
	{ "3", 1001, 1001, 1, 3 },	/* the session of the first user */
	{ "4", 1002, 1002, 1, 4 },	/* the session of the second user */
	{ "4", 1001, 1002, 1, 4 },	/* the first user with another group */
	{ "4", 1001, 1001, 1, 4 },	/* another session of the first user */
	{ "3", 1001, 0, 0, 3 },		/* the first user without a group */
	{ "5", 1003, 1003, 1, 5 },	/* the session of a third user */
	{ "a\nb", 1004, 1004, 1, 7 }	/* a name that would forge a line */
};

/* The index of a session in the table above. */
#define NVS_SESSION_FIRST	0
#define NVS_SESSION_SECOND	1
#define NVS_SESSION_OTHER_GROUP	2
#define NVS_SESSION_SAME_USER	3
#define NVS_SESSION_NO_GROUP	4
#define NVS_SESSION_THIRD	5
#define NVS_SESSION_FORGED	6

/* Nobody is in front. */
#define NVS_NO_SESSION	0xff

/* The fields of a scenario, in the order they come in its text. */
#define NVS_FIELD_NAME	0
#define NVS_FIELD_SESSIONS 1
#define NVS_FIELD_ACTIONS 2
#define NVS_FIELD_FLAGS	3
#define NVS_FIELD_LOG	4
#define NVS_FIELD_LOG_ID	5
#define NVS_FIELD_MAX	6

/* The longest text of a scenario. */
#define NVS_SCENARIO_TEXT_MAX	160

/* One scenario: the sessions that are in front, step by step, and what the
 * daemon is expected to ask the driver for.
 */
struct scenario {
	const char		*name;
	unsigned char		script[NVS_FAKE_EVENTS_MAX];
	const char		*actions;
	unsigned int		n_script;
	unsigned int		run;		/* the steps the daemon runs */
	unsigned int		restart_after;	/* the daemon starts again */
	int			fail_at;	/* the step the source fails at */
	int			driver_fails;	/* the driver refuses the grant */
	int			start_fails;	/* the daemon cannot start */
	/* The uid 0 means root: the daemon never grants it. */
	int			never_root;	/* root is never granted */
	int			adjust;		/* what the fake refuses to do */
	int			step_fails;	/* the step is expected to fail */
	int			x_fail;		/* the driver refuses the grant */
	int			held;		/* the driver holds a grant */
	int			stop_fails;	/* the driver refuses the revoke */
	int			y_fail;		/* the driver refuses the revoke */
	int			drops;		/* the driver gave the grant up */
	int			current_fails;	/* the driver cannot say */
	int			no_from_nobody;	/* the log must not say nobody */
	int			silent;		/* the source does not report a switch */
	int			active_fails;	/* reading the session fails */
	int			stops;		/* the daemon stops at the end */
	const char		*log;		/* a line the log must hold */
	const char		*log_id;	/* the id the log must hold */
	char			text[NVS_SCENARIO_TEXT_MAX];	/* its text */
};

/* What the daemon is expected to ask the driver to do. */
struct expectation {
	enum nvs_action_kind	kind;
	unsigned int		uid;
	unsigned int		gid;
	int			have_gid;
};

/* ------------------------------------------------------------------ */
/* the runner							      */
/* ------------------------------------------------------------------ */

/* The fields of a scenario: the text is cut at the separators. */
static unsigned int
split_fields(char *text, char *fields[NVS_FIELD_MAX])
{
	unsigned int n = 0;
	char *p = text;

	while (n < NVS_FIELD_MAX) {
		char *sep = strchr(p, '|');

		fields[n++] = p;
		if (sep == NULL)
			break;
		*sep = '\0';
		p = sep + 1;
	}
	return (n);
}

/* The flags of a scenario. */
static void
read_flags(const char *flags, struct scenario *c)
{
	unsigned int i;

	for (i = 0; flags[i] != '\0'; i++) {
		switch (flags[i]) {
		case 'r':
			c->restart_after = 1;
			break;
		case 'f':
			c->fail_at = 1;
			break;
		case 'd':
			c->driver_fails = 1;
			break;
		case 's':
			c->start_fails = 1;
			break;
		case 'n':
			/* The daemon never grants root: nobody is in front
			 * is not the root account in front.
			 */
			c->never_root = 1;
			break;
		case 't':
			c->silent = 1;
			break;
		case 'x':
			c->x_fail = 1;
			break;
		case 'e':
			c->step_fails = 1;
			break;
		case 'a':
			c->active_fails = 1;
			c->start_fails = 1;
			break;
		case 'H':
			c->held = 1;
			break;
		case 'm':
			c->no_from_nobody = 1;
			break;
		case 'S':
			c->stops = 1;
			c->stop_fails = 1;
			break;
		case 'y':
			c->y_fail = 1;
			break;
		case 'w':
			c->drops = 1;
			c->stops = 1;
			break;
		case 'k':
			c->current_fails = 1;
			c->stops = 1;
			break;
		case 'z':
			c->stops = 1;
			c->adjust = 2;
			break;
		default:
			CHECK(0, "the scenario has a flag nobody knows");
			break;
		}
	}
}

/* Read a scenario out of its text.  The text is cut at the separators, so it
 * is copied first: every scenario runs through every source.
 */
static void
read_scenario(const char *text, struct scenario *c)
{
	char *fields[NVS_FIELD_MAX];
	unsigned int n;
	unsigned int i;

	memset(c, 0, sizeof(*c));
	snprintf(c->text, sizeof(c->text), "%s", text);
	n = split_fields(c->text, fields);
	if (n < NVS_FIELD_MAX) {
		current_case = "a scenario that is not whole";
		CHECK(n == NVS_FIELD_MAX, "the scenario has all its fields");
		return;
	}

	c->name = fields[NVS_FIELD_NAME];
	c->actions = fields[NVS_FIELD_ACTIONS];
	c->log = fields[NVS_FIELD_LOG];
	c->log_id = fields[NVS_FIELD_LOG_ID];

	/* The sessions that are in front, one character per step. */
	for (i = 0; fields[NVS_FIELD_SESSIONS][i] != '\0'; i++) {
		char c2 = fields[NVS_FIELD_SESSIONS][i];

		if (i >= NVS_FAKE_EVENTS_MAX)
			break;
		if (c2 == '-')
			c->script[i] = NVS_NO_SESSION;
		else
			c->script[i] = (unsigned char)(c2 - '0');
		c->n_script = i + 1;
	}
	/* The daemon walks every step but the first: the first is the session
	 * in front when it starts.
	 */
	c->run = c->n_script > 0 ? c->n_script - 1 : 0;

	read_flags(fields[NVS_FIELD_FLAGS], c);
}

/* The actions of one step: the part of the string of the scenario that
 * belongs to it.
 */
static const char *
step_actions(const char *actions, unsigned int step)
{
	const char *p = actions;
	unsigned int i;

	for (i = 0; i < step; i++) {
		p = strchr(p, ',');
		if (p == NULL)
			return ("");
		p++;
	}
	return (p);
}

/* What the daemon is expected to ask the driver for, step by step. */
static unsigned int
expected_actions(const struct scenario *c, struct expectation *out,
    unsigned int max)
{
	unsigned int i;
	unsigned int n = 0;

	for (i = 0; i <= c->run && i < c->n_script; i++) {
		unsigned char idx = c->script[i];
		const struct session *s;
		const char *a = step_actions(c->actions, i);
		size_t j;

		/* Nobody is in front: there is no credential to name, and
		 * the only action there is the revoke.
		 */
		s = idx == NVS_NO_SESSION ? &sessions[NVS_SESSION_FIRST] :
		    &sessions[idx];
		for (j = 0; a[j] != '\0' && a[j] != ','; j++) {
			if (n >= max)
				break;
			if (a[j] == 'R') {
				out[n].kind = NVS_ACTION_REVOKE;
				out[n].uid = 0;
				out[n].gid = 0;
				out[n].have_gid = 0;
			} else {
				out[n].kind = NVS_ACTION_GRANT;
				out[n].uid = s->uid;
				out[n].gid = s->gid;
				out[n].have_gid = s->have_gid;
			}
			n++;
		}
	}
	/* The daemon stopped: the grant goes with it.
	 */
	if (c->adjust == 2 && n < max) {
		out[n].kind = NVS_ACTION_REVOKE;
		out[n].uid = 0;
		out[n].gid = 0;
		out[n].have_gid = 0;
		n++;
	}
	return (n);
}

/* Check the actions the daemon asked the driver for. */
static void
check_actions(const struct nvs_fake_sink *sink,
    const struct expectation *want, unsigned int n_want)
{
	unsigned int i;

	CHECKF(sink->n_actions == n_want,
	    "the daemon asked the driver for %u actions, not %u",
	    sink->n_actions, n_want);
	for (i = 0; i < n_want && i < sink->n_actions; i++) {
		CHECKF(sink->actions[i].kind == want[i].kind,
		    "action %u is not the one that was asked for", i);
		if (want[i].kind != NVS_ACTION_GRANT)
			continue;
		CHECKF(sink->actions[i].uid == want[i].uid,
		    "action %u grants uid %u, not %u", i,
		    sink->actions[i].uid, want[i].uid);
		CHECKF(sink->actions[i].have_gid == want[i].have_gid,
		    "action %u names a group where none was asked for", i);
		if (want[i].have_gid) {
			CHECKF(sink->actions[i].gid == want[i].gid,
			    "action %u grants gid %u, not %u", i,
			    sink->actions[i].gid, want[i].gid);
		}
	}
}

/* The script of the source: the session in front at every step. */
static void
build_script(struct nvs_fake_source *fake, enum nvs_fake_kind kind,
    const struct scenario *c)
{
	unsigned int i;

	fake->n_events = c->n_script;
	for (i = 0; i < c->n_script; i++) {
		unsigned char idx = c->script[i];
		const struct session *s;

		if (idx == NVS_NO_SESSION) {
			fake->events[i].have_session = 0;
			continue;
		}
		s = &sessions[idx];
		fake->events[i].have_session = 1;
		nvs_fake_session_name(kind, fake->events[i].session.id,
		    sizeof(fake->events[i].session.id), s->tag);
		fake->events[i].session.uid = s->uid;
		fake->events[i].session.gid = s->gid;
		fake->events[i].session.have_gid = s->have_gid;
		fake->events[i].session.vt = s->vt;
	}

	/* A switch the source does not report: the session in front changes
	 * and the source says nothing.
	 */
	if (c->silent && c->n_script > 1) {
		fake->silent[0] = fake->events[1].session;
		fake->n_silent = 1;
	}
}

/* The checks after the daemon ran. */
static void
check_case(const struct nvs_fake_sink *sink, const char *logbuf,
    size_t loglen, enum nvs_fake_kind kind, const struct scenario *c)
{
	struct expectation want[NVS_FAKE_ACTIONS_MAX];
	char idbuf[NVS_SESSION_ID_MAX];
	unsigned int i;
	unsigned int n_want;

	n_want = expected_actions(c, want, NVS_FAKE_ACTIONS_MAX);
	check_actions(sink, want, n_want);
	CHECKF(loglen <= NVS_FAKE_LOG_MAX,
	    "the log of the case grew past %d bytes", NVS_FAKE_LOG_MAX);
	CHECKF(strstr(logbuf, c->log) != NULL,
	    "the log does not hold \"%s\"", c->log);
	if (c->no_from_nobody) {
		CHECK(strstr(logbuf, "from nobody") == NULL,
		    "the log says that the grant came from nobody");
	}
	if (c->log_id != NULL && c->log_id[0] != '\0') {
		nvs_fake_session_name(kind, idbuf, sizeof(idbuf), c->log_id);
		CHECKF(strstr(logbuf, idbuf) != NULL,
		    "the log does not name the session %s", idbuf);
	}
	/* A session that is not in front is never granted: the daemon never
	 * grants root, not even when nobody is in front.
	 */
	if (c->never_root) {
		for (i = 0; i < sink->n_actions; i++) {
			if (sink->actions[i].kind != NVS_ACTION_GRANT)
				continue;
			CHECKF(sink->actions[i].uid != 0,
			    "the daemon granted uid %u, which is not in front",
			    sink->actions[i].uid);
		}
	}
}

static void
run_case(enum nvs_fake_kind kind, const struct scenario *c)
{
	struct nvs_fake_source fake;
	struct nvs_fake_sink sink;
	struct nvs_daemon daemon;
	char *logbuf = NULL;
	size_t loglen = 0;
	FILE *logf;
	unsigned int i;
	int rc;

	nvs_fake_source_init(&fake, kind);
	nvs_fake_sink_init(&sink);
	build_script(&fake, kind, c);

	logf = open_memstream(&logbuf, &loglen);
	if (logf == NULL) {
		printf("FAIL the log of %s cannot be opened\n", c->name);
		failures++;
		return;
	}

	memset(&daemon, 0, sizeof(daemon));
	daemon.source = &fake.source;
	daemon.sink = &sink.sink;
	daemon.log.out = logf;

	/* The driver refuses the grant of the plan: the revoke before it went
	 * through.
	 */
	if (c->x_fail)
		sink.fail_at = 3;
	if (c->y_fail)
		sink.fail_at = 2;
	/* The driver holds a grant when the daemon starts.
	 */
	if (c->held)
		nvs_fake_sink_hold(&sink, sessions[NVS_SESSION_FIRST].uid);
	/* Reading the session in front fails once.
	 */
	if (c->active_fails)
		fake.active_fails = 1;
	if (c->driver_fails)
		sink.fail_next = 1;

	rc = nvs_daemon_start(&daemon);
	/* The driver gave the grant up by itself: the daemon does not know.
	 */
	if (c->drops)
		sink.current.have_grant = 0;
	/* The driver cannot say what it holds from now on.
	 */
	if (c->current_fails)
		sink.current_fails = 1;
	if (c->start_fails) {
		CHECK(rc != 0, "the daemon started when it could not");
	} else {
		CHECK(rc == 0, "the daemon starts");
	}

	for (i = 0; i < c->run; i++) {
		if (c->fail_at > 0 && (unsigned int)c->fail_at == i + 1)
			fake.fail_next = 1;
		rc = nvs_daemon_step(&daemon);
		if (c->step_fails && i == 0)
			CHECK(rc != 0, "the daemon stepped when the driver refused");
		else
			CHECK(rc == 0, "the daemon steps");
		if (c->restart_after > 0 && c->restart_after == i + 1) {
			/* The daemon starts again: it keeps nothing, it reads
			 * the grant in force and the session in front.
			 */
			memset(&daemon, 0, sizeof(daemon));
			daemon.source = &fake.source;
			daemon.sink = &sink.sink;
			daemon.log.out = logf;
			CHECK(nvs_daemon_start(&daemon) == 0,
			    "the daemon starts again");
		}
	}
	/* The daemon stops: the grant goes with it.
	 */
	if (c->stops) {
		rc = nvs_daemon_stop(&daemon);
		if (c->stop_fails)
			CHECK(rc != 0, "the daemon stopped with the grant in force");
		else
			CHECK(rc == 0, "the daemon stops");
	}
	fflush(logf);

	check_case(&sink, logbuf, loglen, kind, c);
	fclose(logf);
	free(logbuf);
}

/* ------------------------------------------------------------------ */
/* the scenarios						      */
/* ------------------------------------------------------------------ */

/*
 * The scenarios, one text each:
 *
 *   name | the sessions in front, one character per step | the actions of
 *   every step, one letter each (G for the grant of the credential of that
 *   step, R for the revoke), the steps separated by a comma | the flags
 *   (r: the daemon starts again, f: the source fails, d: the driver
 *   refuses, s: the daemon cannot start, n: the second user is never
 *   granted) | a line the log must hold | the session the log must name
 *
 * The sessions are the ones of the table above; a dash means that nobody is
 * in front.
 */
static char cases[][NVS_SCENARIO_TEXT_MAX] = {
	"a session in front|0|G||granted to uid 1001|3",
	"the front moves to another user|01|G,RG||grant moved from uid 1001|4",
	"the session logs out|0-|G,R||grant revoked: nobody is in front|3",
	"two users|010|G,RG,RG||grant moved from uid 1002|3",
	"the session in front dies|0-|G,R|n|grant revoked: nobody is in front|3",
	"the source dies|0-|G,R|f|the source failed|3",
	"rapid switching|0101|G,RG,RG,RG||vt 3 to uid 1002 (gid 1002)|4",
	"the daemon starts again|01|G,RG|r|the grant stays with the same credential|4",
	"another session of the same user|03|G,||the grant stays with the same credential|4",
	"the session changes its group|02|G,RG||grant moved from uid 1001 (gid 1001)|4",
	"the driver refuses the grant|0||ds|the driver did not take the grant|",
	"a session that is not in front|0|G|n|granted to uid 1001|3",
	"a session without a group|4|G||granted to uid 1001 session|3",
	"the switch the source does not report|01|G,RG|t|grant moved from uid 1001|4",
	"the driver refuses the grant|01|G,R|xe|the driver did not take the grant|",
	"the daemon reads the grant back|011|G,R,G|xe||",
	"reading the session in front fails|0||a|the source did not say which session is in front|",
	"the daemon cannot read the session and the driver holds a grant|0|R|aH|the source did not say which session is in front|",
	"the daemon stops|0|G|z|grant revoked: nobody is in front|3",
	"the daemon starts again and the front moves on|015|G,RG,RG|rm|grant moved from uid 1002|5",
	"the name of a session cannot forge a line|6|G||%0Ab|",
	"the driver refuses the revoke when the daemon stops|0|G|yS|the driver did not take the revoke|",
	"the driver gave the grant up by itself|0|G|w||",
	"the driver cannot say what it holds|0|G|kz||"
};

int
main(void)
{
	static const enum nvs_fake_kind kinds[] = {
		NVS_FAKE_SESSION_MANAGER, NVS_FAKE_SEAT, NVS_FAKE_CONSOLE
	};
	unsigned int i, k;

	for (k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			struct scenario c;

			read_scenario(cases[i], &c);
			current_case = c.name;
			run_case(kinds[k], &c);
		}
	}

	if (failures != 0) {
		printf("%s: %d of %d checks failed\n", __FILE__, failures,
		    checks);
		return (1);
	}
	printf("%s: %d checks passed\n", __FILE__, checks);
	return (0);
}
