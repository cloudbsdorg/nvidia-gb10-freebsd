/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_follow_fake.h - the fakes the seat daemon is driven against
 * (Track #2730).
 *
 * The daemon learns which session is in front from a source and gives the
 * grant to the driver through a sink (src/nvidia-seat/nvs_source.h and
 * nvs_grant.h).  The fakes here stand for both: a scripted source that says
 * which session is in front and when that changes, and a sink that records
 * what the daemon asked the driver to do and holds the grant in force.
 *
 * The source is scripted in three flavours, one per controller the daemon
 * can watch (the session manager on the bus, the seat of the compositor and
 * the console itself).  The name of a session differs from one to the other;
 * the rule the daemon runs does not.
 */
#ifndef _NVS_FAKE_H_
#define _NVS_FAKE_H_

#include <stddef.h>

#include "nvs_daemon.h"
#include "nvs_follow.h"
#include "nvs_grant.h"
#include "nvs_log.h"
#include "nvs_source.h"

/* The longest script a fake source holds. */
#define NVS_FAKE_EVENTS_MAX	16
/* The longest list of actions a fake sink holds. */
#define NVS_FAKE_ACTIONS_MAX	32
/* The longest log a case reads. */
#define NVS_FAKE_LOG_MAX	8192

/* The controller a fake source stands for. */
enum nvs_fake_kind {
	NVS_FAKE_SESSION_MANAGER = 0,	/* the session manager on the bus */
	NVS_FAKE_SEAT,			/* the seat the compositor sits on */
	NVS_FAKE_CONSOLE		/* the console itself */
};

/* One step of the script: the session in front after it, or nobody. */
struct nvs_fake_event {
	int		have_session;
	struct nvs_session session;
};

/* A scripted source. */
struct nvs_fake_source {
	struct nvs_source	source;
	enum nvs_fake_kind	kind;
	struct nvs_fake_event	events[NVS_FAKE_EVENTS_MAX];
	unsigned int		n_events;
	unsigned int		next;		/* the step the script is at */
	struct nvs_session	current;	/* the session in front now */
	int			have_current;
	int			opened;		/* the source was opened once */
	int			fail_next;	/* the source fails once */
	int			active_fails;	/* reading the session fails */
	/* A switch the source does not report: the session in front changes
	 * and the source says nothing, so the daemon has to look again.
	 */
	struct nvs_session	silent[NVS_FAKE_EVENTS_MAX];
	unsigned int		n_silent;
	unsigned int		next_silent;
};

/* One thing the daemon asked the driver to do. */
struct nvs_fake_action {
	enum nvs_action_kind	kind;
	unsigned int		uid;
	unsigned int		gid;
	int			have_gid;
};

/* A sink that records and holds the grant in force. */
struct nvs_fake_sink {
	struct nvs_grant_sink	sink;
	struct nvs_fake_action	actions[NVS_FAKE_ACTIONS_MAX];
	unsigned int		n_actions;
	struct nvs_grant_state	current;	/* the grant the driver holds */
	int			fail_next;	/* the driver refuses once */
	unsigned int		fail_at;	/* the action the driver refuses */
	int			drops;		/* the driver gave the grant up */
	int			current_fails;	/* the driver cannot say */
};

/* The operations the fakes answer with. */
extern const struct nvs_source_ops fake_source_ops;
extern const struct nvs_grant_sink_ops fake_sink_ops;

/* The name of the controller, for the log and the test output. */
const char *nvs_fake_kind_name(enum nvs_fake_kind kind);

/* The name a controller gives its session ("session3", "seat0.3", "3"). */
void nvs_fake_session_name(enum nvs_fake_kind kind, char *buf, size_t len,
    const char *tag);

/* A source that says nothing yet. */
void nvs_fake_source_init(struct nvs_fake_source *fake,
    enum nvs_fake_kind kind);

/* A sink that holds no grant. */
void nvs_fake_sink_init(struct nvs_fake_sink *sink);

/* A sink that holds a grant, as a daemon that starts again finds. */
void nvs_fake_sink_hold(struct nvs_fake_sink *sink, unsigned int uid);

#endif /* _NVS_FAKE_H_ */
