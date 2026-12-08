/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_daemon.c - the seat daemon: the grant follows the active session
 * (Track #2730).
 *
 * See nvs_daemon.h for what the daemon does.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "nvs_daemon.h"

/* The name of the session a grant belongs to when the daemon does not know
 * it: the driver holds the grant, but the daemon was not there when it was
 * given.
 */
#define NVS_GRANT_ID_UNKNOWN	"(unknown)"

/* The name of the source the daemon follows. */
static const char *
nvs_daemon_source_name(const struct nvs_daemon *daemon)
{
	if (daemon->source == NULL || daemon->source->ops == NULL)
		return ("none");
	if (daemon->source->ops->name == NULL)
		return ("none");
	return (daemon->source->ops->name);
}

/* Read the grant the driver holds.  The driver is the source of truth: a
 * daemon that starts again finds what it left, and a plan that failed
 * halfway leaves what the driver actually took.
 */
static int
nvs_daemon_read_grant(struct nvs_daemon *daemon)
{
	struct nvs_grant_state held;

	memset(&held, 0, sizeof(held));
	if (daemon->sink->ops->current(daemon->sink, &held) != 0)
		return (-1);
	daemon->grant = held;
	if (!held.have_grant) {
		daemon->have_granted = 0;
		memset(&daemon->granted, 0, sizeof(daemon->granted));
		return (0);
	}
	/* The driver holds a grant: the credential is known, the session is
	 * not (the daemon was not there when the grant was given).
	 */
	if (!daemon->have_granted || daemon->granted.uid != held.uid ||
	    daemon->granted.have_gid != held.have_gid ||
	    (held.have_gid && daemon->granted.gid != held.gid)) {
		snprintf(daemon->granted.id, sizeof(daemon->granted.id), "%s",
		    NVS_GRANT_ID_UNKNOWN);
		daemon->granted.vt = -1;
	}
	daemon->granted.uid = held.uid;
	daemon->granted.gid = held.gid;
	daemon->granted.have_gid = held.have_gid;
	daemon->have_granted = 1;
	return (0);
}

/*
 * Give the display back to the seat daemon: the grant goes away, whatever
 * the daemon believes it holds.  The driver is asked what it holds, and the
 * answer is not taken on trust: a revoke that the driver refuses leaves the
 * grant in force, and the daemon says so.
 */
static int
nvs_daemon_drop_grant(struct nvs_daemon *daemon)
{
	struct nvs_grant_state held;
	int known;
	int err;
	int rc;

	if (!daemon->sink_open)
		return (0);
	memset(&held, 0, sizeof(held));
	known = daemon->sink->ops->current(daemon->sink, &held) == 0;
	if (known && !held.have_grant)
		return (0);
	/* The driver does not say what it holds: the grant goes away all the
	 * same, because the daemon does not know who has it.
	 */
	err = errno;
	rc = daemon->sink->ops->revoke(daemon->sink);
	if (rc != 0) {
		nvs_log_error(&daemon->log, "the driver did not take the revoke",
		    strerror(errno));
		(void)nvs_daemon_read_grant(daemon);
		return (-1);
	}
	nvs_log_change(&daemon->log, NVS_CHANGE_REVOKED,
	    daemon->have_granted ? &daemon->granted : NULL, NULL);
	(void)nvs_daemon_read_grant(daemon);
	if (!known)
		nvs_log_error(&daemon->log,
		    "the driver did not say which grant is in force",
		    strerror(err));
	return (0);
}

/* Does the session in front name the same session as the one that has the
 * grant?  The grant names a credential, so two sessions of the same user are
 * one grant; the log still says that the session in front changed.
 */
static int
nvs_daemon_same_session(const struct nvs_daemon *daemon,
    const struct nvs_session *active)
{
	if (!daemon->have_granted)
		return (0);
	return (strcmp(daemon->granted.id, active->id) == 0);
}

/* Carry out the plan: tell the driver, then say what happened. */
static int
nvs_daemon_apply(struct nvs_daemon *daemon, const struct nvs_session *active)
{
	struct nvs_follow_plan plan;
	struct nvs_grant_state next;
	unsigned int i;

	nvs_follow_decide(&daemon->grant, active, &plan);
	if (!nvs_follow_changes(&daemon->grant, &plan)) {
		/* The credential is the same: the grant stays where it is, and
		 * the session in front is named all the same.
		 */
		if (active != NULL && !nvs_daemon_same_session(daemon, active)) {
			nvs_log_change(&daemon->log, NVS_CHANGE_KEPT, NULL,
			    active);
			daemon->granted = *active;
			daemon->have_granted = 1;
		}
		return (0);
	}

	for (i = 0; i < plan.n; i++) {
		const struct nvs_action *a = &plan.actions[i];
		int rc = 0;

		switch (a->kind) {
		case NVS_ACTION_REVOKE:
			rc = daemon->sink->ops->revoke(daemon->sink);
			break;
		case NVS_ACTION_GRANT:
			rc = daemon->sink->ops->grant(daemon->sink, a->uid,
			    a->have_gid, a->gid);
			break;
		case NVS_ACTION_NONE:
			/* Nothing to do. */
			continue;
		}
		if (rc != 0) {
			nvs_log_error(&daemon->log,
			    "the driver did not take the grant", strerror(errno));
			/* The driver took the actions before this one, so the
			 * daemon reads back what it holds: it does not plan
			 * from a state the driver does not have.
			 */
			(void)nvs_daemon_read_grant(daemon);
			return (-1);
		}
	}

	nvs_follow_apply(&daemon->grant, &plan, &next);
	daemon->grant = next;

	/* Say what happened: the grant, the move or the end of it. */
	if (plan.n == 1 && plan.actions[0].kind == NVS_ACTION_REVOKE) {
		nvs_log_change(&daemon->log, NVS_CHANGE_REVOKED,
		    daemon->have_granted ? &daemon->granted : NULL, NULL);
		daemon->have_granted = 0;
		memset(&daemon->granted, 0, sizeof(daemon->granted));
		return (0);
	}
	if (plan.n == 1 && plan.actions[0].kind == NVS_ACTION_GRANT) {
		nvs_log_change(&daemon->log, NVS_CHANGE_GRANTED, NULL, active);
	} else {
		nvs_log_change(&daemon->log, NVS_CHANGE_MOVED,
		    daemon->have_granted ? &daemon->granted : NULL, active);
	}
	if (active != NULL) {
		daemon->granted = *active;
		daemon->have_granted = 1;
	}
	return (0);
}

/* Read the session in front.  Returns 0 with *out filled, 1 when nobody is
 * in front and -1 when the source failed.
 */
static int
nvs_daemon_active(struct nvs_daemon *daemon, struct nvs_session *out)
{
	int rc;

	memset(out, 0, sizeof(*out));
	rc = daemon->source->ops->active(daemon->source, out);
	if (rc == NVS_SOURCE_ERROR)
		return (-1);
	if (rc == NVS_SOURCE_NO_SESSION)
		return (1);
	return (0);
}

int
nvs_daemon_start(struct nvs_daemon *daemon)
{
	struct nvs_session active;
	int rc;

	if (daemon->source == NULL || daemon->sink == NULL) {
		nvs_log_error(&daemon->log, "the daemon has no source or no "
		    "sink", NULL);
		return (-1);
	}
	if (daemon->source->ops->open(daemon->source) != 0) {
		nvs_log_error(&daemon->log, "the source is not there",
		    strerror(errno));
		return (-1);
	}
	daemon->source_open = 1;
	if (daemon->sink->ops->open(daemon->sink) != 0) {
		nvs_log_error(&daemon->log, "the node of the driver is not "
		    "there", strerror(errno));
		daemon->source->ops->close(daemon->source);
		daemon->source_open = 0;
		return (-1);
	}
	daemon->sink_open = 1;
	/* The grant the driver holds: a daemon that starts again does not
	 * take the display away from the session that has it.  The daemon
	 * does not know which session it belongs to, so it says so.
	 */
	if (nvs_daemon_read_grant(daemon) != 0) {
		nvs_log_error(&daemon->log, "the driver did not say which "
		    "grant is in force", strerror(errno));
		/* The daemon does not know what the driver holds: the grant
		 * goes away all the same.
		 */
		(void)nvs_daemon_drop_grant(daemon);
		return (-1);
	}
	rc = nvs_daemon_active(daemon, &active);
	if (rc < 0) {
		nvs_log_error(&daemon->log, "the source did not say which session "
		    "is in front", strerror(errno));
		/* The daemon does not know who is in front: the grant goes
		 * away, so that nobody has the display by accident.
		 */
		(void)nvs_daemon_drop_grant(daemon);
		return (-1);
	}
	if (nvs_daemon_apply(daemon, rc == 1 ? NULL : &active) != 0)
		return (-1);
	/* The daemon is up: it says so once it is in order.
	 */
	nvs_log_started(&daemon->log, nvs_daemon_source_name(daemon));
	return (0);
}

int
nvs_daemon_step(struct nvs_daemon *daemon)
{
	struct nvs_session active;
	int rc;

	rc = daemon->source->ops->wait(daemon->source, &active,
	    NVS_WAIT_TIMEOUT_MS);
	if (rc == NVS_SOURCE_ERROR) {
		/* The daemon does not know who is in front any more: the grant
		 * goes away, so that nobody has the display by accident.
		 */
		nvs_log_error(&daemon->log, "the source failed", strerror(errno));
		if (nvs_daemon_drop_grant(daemon) != 0)
			return (-1);
		return (0);
	}
	/* A timeout is not a change, but the daemon looks again all the same:
	 * a change the source did not report must not leave the grant with
	 * the wrong user.
	 */

	rc = nvs_daemon_active(daemon, &active);
	if (rc < 0) {
		nvs_log_error(&daemon->log, "the source did not say which session "
		    "is in front", strerror(errno));
		if (nvs_daemon_drop_grant(daemon) != 0)
			return (-1);
		return (0);
	}
	return (nvs_daemon_apply(daemon, rc == 1 ? NULL : &active));
}

int
nvs_daemon_stop(struct nvs_daemon *daemon)
{
	int rc;

	/* The daemon is going away and nobody is watching the seat any more:
	 * the grant goes with it, so that nobody has the display by accident.
	 */
	rc = nvs_daemon_drop_grant(daemon);
	if (daemon->sink_open && daemon->sink != NULL) {
		daemon->sink->ops->close(daemon->sink);
		daemon->sink_open = 0;
	}
	if (daemon->source_open && daemon->source != NULL) {
		daemon->source->ops->close(daemon->source);
		daemon->source_open = 0;
	}
	return (rc);
}
