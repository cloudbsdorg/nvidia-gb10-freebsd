/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_log.h - what the daemon says when the grant moves.
 *
 * Every change of the grant is logged: the daemon is the only thing that
 * knows which session is in front, so its log is the record of who had the
 * display and when.
 */
#ifndef _NVS_LOG_H_
#define _NVS_LOG_H_

#include <stdio.h>

#include "nvs_follow.h"

/* The kind of change the log names. */
enum nvs_change_kind {
	NVS_CHANGE_GRANTED = 0,	/* the display was given to a session */
	NVS_CHANGE_MOVED,	/* the display went from one session to another */
	NVS_CHANGE_REVOKED,	/* nobody is in front: the display is the daemon's */
	NVS_CHANGE_KEPT		/* the session changed, the credential did not */
};

struct nvs_log {
	FILE	*out;	/* where the lines go; stderr in the daemon */
};

/* The daemon is up and follows the session of this source. */
void nvs_log_started(struct nvs_log *log, const char *source_name);

/* The grant changed.  from is the session that had it, to the one that has
 * it now (NULL when nobody has it).
 */
void nvs_log_change(struct nvs_log *log, enum nvs_change_kind kind,
    const struct nvs_session *from, const struct nvs_session *to);

/* Something failed: the daemon says what, and why. */
void nvs_log_error(struct nvs_log *log, const char *what, const char *why);

/* The session as the log names it: uid 1001 (gid 100) session "3" vt 3. */
void nvs_log_session(char *buf, size_t len, const struct nvs_session *session);

#endif /* _NVS_LOG_H_ */
