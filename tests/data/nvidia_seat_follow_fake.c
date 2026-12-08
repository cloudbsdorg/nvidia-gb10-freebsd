/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_follow_fake.c - the fakes the seat daemon is driven against
 * (Track #2730).
 *
 * See nvidia_seat_follow_fake.h for what they stand for.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "nvidia_seat_follow_fake.h"

const char *
nvs_fake_kind_name(enum nvs_fake_kind kind)
{
	switch (kind) {
	case NVS_FAKE_SESSION_MANAGER:
		return ("session-manager");
	case NVS_FAKE_SEAT:
		return ("seat");
	case NVS_FAKE_CONSOLE:
		return ("console");
	}
	return ("fake");
}

void
nvs_fake_session_name(enum nvs_fake_kind kind, char *buf, size_t len,
    const char *tag)
{
	switch (kind) {
	case NVS_FAKE_SESSION_MANAGER:
		snprintf(buf, len, "session%s", tag);
		break;
	case NVS_FAKE_SEAT:
		snprintf(buf, len, "seat0.%s", tag);
		break;
	case NVS_FAKE_CONSOLE:
		snprintf(buf, len, "%s", tag);
		break;
	}
}

void
nvs_fake_source_init(struct nvs_fake_source *fake, enum nvs_fake_kind kind)
{
	memset(fake, 0, sizeof(*fake));
	fake->kind = kind;
	fake->source.ops = &fake_source_ops;
	fake->source.priv = fake;
}

/* The source starts: the first step of the script is the session in front
 * when the daemon starts.  A source that is opened again keeps its place:
 * the bus and the console do not rewind when the daemon comes back.
 */
static int
nvs_fake_source_open(struct nvs_source *source)
{
	struct nvs_fake_source *fake = source->priv;

	if (fake->opened)
		return (0);
	fake->opened = 1;
	fake->next = 0;
	fake->have_current = 0;
	memset(&fake->current, 0, sizeof(fake->current));
	if (fake->n_events > 0) {
		if (fake->events[0].have_session) {
			fake->current = fake->events[0].session;
			fake->have_current = 1;
		}
		fake->next = 1;
	}
	return (0);
}

/* Who is in front now. */
static int
nvs_fake_source_active(struct nvs_source *source, struct nvs_session *out)
{
	struct nvs_fake_source *fake = source->priv;

	if (fake->active_fails) {
		fake->active_fails = 0;
		errno = EIO;
		return (NVS_SOURCE_ERROR);
	}
	if (!fake->have_current)
		return (NVS_SOURCE_NO_SESSION);
	*out = fake->current;
	return (NVS_SOURCE_CHANGED);
}

/* Wait for the session in front to change. */
static int
nvs_fake_source_wait(struct nvs_source *source, struct nvs_session *out,
    int timeout_ms)
{
	struct nvs_fake_source *fake = source->priv;

	(void)out;
	(void)timeout_ms;

	if (fake->fail_next) {
		fake->fail_next = 0;
		errno = EIO;
		return (NVS_SOURCE_ERROR);
	}
	/* A switch the source does not report: the session in front changes
	 * and the source says nothing.
	 */
	if (fake->next_silent < fake->n_silent) {
		fake->current = fake->silent[fake->next_silent++];
		fake->have_current = 1;
		return (NVS_SOURCE_TIMEOUT);
	}
	if (fake->next >= fake->n_events)
		return (NVS_SOURCE_TIMEOUT);

	fake->have_current = fake->events[fake->next].have_session;
	if (fake->have_current)
		fake->current = fake->events[fake->next].session;
	else
		memset(&fake->current, 0, sizeof(fake->current));
	fake->next++;
	return (NVS_SOURCE_CHANGED);
}

static void
nvs_fake_source_close(struct nvs_source *source)
{
	(void)source;
}

const struct nvs_source_ops fake_source_ops = {
	.name = "fake",
	.open = nvs_fake_source_open,
	.active = nvs_fake_source_active,
	.wait = nvs_fake_source_wait,
	.close = nvs_fake_source_close,
};

void
nvs_fake_sink_init(struct nvs_fake_sink *sink)
{
	memset(sink, 0, sizeof(*sink));
	sink->sink.ops = &fake_sink_ops;
	sink->sink.priv = sink;
}

/* The driver holds a grant when the daemon starts: a daemon that starts
 * again finds what it left.
 */
void
nvs_fake_sink_hold(struct nvs_fake_sink *sink, unsigned int uid)
{
	sink->current.have_grant = 1;
	sink->current.uid = uid;
	sink->current.gid = uid;
	sink->current.have_gid = 1;
}

/* The sink opens the node of the driver: the fake has none, and the grant
 * it holds survives a re-open, because the driver keeps it.
 */
static int
nvs_fake_sink_open(struct nvs_grant_sink *sink)
{
	(void)sink;
	return (0);
}

/* The grant the driver holds. */
static int
nvs_fake_sink_current(struct nvs_grant_sink *sink, struct nvs_grant_state *out)
{
	struct nvs_fake_sink *fake = sink->priv;

	if (fake->current_fails) {
		errno = EIO;
		return (-1);
	}
	*out = fake->current;
	return (0);
}

/* Does the driver refuse this action? */
static int
nvs_fake_sink_refuses(struct nvs_fake_sink *fake)
{
	if (fake->fail_at != 0 && fake->n_actions + 1 == fake->fail_at) {
		fake->fail_at = 0;
		errno = EIO;
		return (1);
	}
	if (fake->fail_next) {
		fake->fail_next = 0;
		errno = EIO;
		return (1);
	}
	return (0);
}

/* Give the display to a credential. */
static int
nvs_fake_sink_grant(struct nvs_grant_sink *sink, unsigned int uid,
    int have_gid, unsigned int gid)
{
	struct nvs_fake_sink *fake = sink->priv;

	if (nvs_fake_sink_refuses(fake))
		return (-1);
	if (fake->n_actions >= NVS_FAKE_ACTIONS_MAX)
		return (-1);
	fake->actions[fake->n_actions].kind = NVS_ACTION_GRANT;
	fake->actions[fake->n_actions].uid = uid;
	fake->actions[fake->n_actions].gid = gid;
	fake->actions[fake->n_actions].have_gid = have_gid;
	fake->n_actions++;
	fake->current.have_grant = 1;
	fake->current.uid = uid;
	fake->current.gid = gid;
	fake->current.have_gid = have_gid;
	return (0);
}

/* The display is the seat daemon's alone again. */
static int
nvs_fake_sink_revoke(struct nvs_grant_sink *sink)
{
	struct nvs_fake_sink *fake = sink->priv;

	if (nvs_fake_sink_refuses(fake))
		return (-1);
	if (fake->n_actions >= NVS_FAKE_ACTIONS_MAX)
		return (-1);
	fake->actions[fake->n_actions].kind = NVS_ACTION_REVOKE;
	fake->actions[fake->n_actions].uid = 0;
	fake->actions[fake->n_actions].gid = 0;
	fake->actions[fake->n_actions].have_gid = 0;
	fake->n_actions++;
	fake->current.have_grant = 0;
	fake->current.uid = 0;
	fake->current.gid = 0;
	fake->current.have_gid = 0;
	return (0);
}

static void
nvs_fake_sink_close(struct nvs_grant_sink *sink)
{
	(void)sink;
}

const struct nvs_grant_sink_ops fake_sink_ops = {
	.open = nvs_fake_sink_open,
	.current = nvs_fake_sink_current,
	.grant = nvs_fake_sink_grant,
	.revoke = nvs_fake_sink_revoke,
	.close = nvs_fake_sink_close,
};
