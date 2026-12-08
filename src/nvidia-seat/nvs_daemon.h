/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_daemon.h - the seat daemon: the grant follows the active session.
 *
 * The daemon holds no display of its own: it owns the grant and gives it to
 * the session that is in front on the seat.  It reads the session in front
 * from a source, asks the rule (nvs_follow.h) what to do with the grant and
 * tells the driver through a sink (nvs_grant.h).  It grants only: it never
 * takes the display for itself.
 */
#ifndef _NVS_DAEMON_H_
#define _NVS_DAEMON_H_

#include "nvs_follow.h"
#include "nvs_grant.h"
#include "nvs_log.h"
#include "nvs_source.h"

struct nvs_daemon {
	struct nvs_source	*source;	/* where the session comes from */
	struct nvs_grant_sink	*sink;		/* how the grant reaches the driver */
	struct nvs_grant_state	grant;		/* the grant in force */
	struct nvs_session	granted;	/* the session the grant is for */
	int			have_granted;
	struct nvs_log		log;
	int			source_open;	/* the source was opened */
	int			sink_open;	/* the node of the driver is open */
};

/*
 * Open the source and the sink, read the grant the driver holds and the
 * session that is in front, and bring the grant in line with it.  This is
 * what the daemon does when it starts: the state is rebuilt from the session
 * in front and from the grant the driver holds, not from anything kept from
 * before.
 */
int nvs_daemon_start(struct nvs_daemon *daemon);

/*
 * Wait for the session in front to change and bring the grant in line with
 * it.  Returns 0 when the daemon is in order and -1 when it is not: the
 * source failed or the driver did not take the grant.  A failure of the
 * source leaves the daemon without a grant (the display goes back to the
 * console); a failure of the driver stops the daemon.
 */
int nvs_daemon_step(struct nvs_daemon *daemon);

/*
 * Give the source and the sink back.  The grant goes with the daemon: it
 * returns 0 when the driver took the revoke and -1 when it did not, so that
 * a caller knows that the display is still granted to a session nobody
 * watches.
 */
int nvs_daemon_stop(struct nvs_daemon *daemon);

#endif /* _NVS_DAEMON_H_ */
