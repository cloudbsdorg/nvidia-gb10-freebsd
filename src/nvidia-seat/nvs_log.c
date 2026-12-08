/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_log.c - what the daemon says when the grant moves (Track #2730).
 *
 * See nvs_log.h for the lines.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "nvs_log.h"

/* The name of the program in every line. */
#define NVS_LOG_PREFIX	"nvidia-seat: "

/* The bytes of a name that go into the log as they are. */
static int
nvs_log_safe(int c)
{
	return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ':' ||
	    c == '-');
}

/*
 * The name of a session, encoded: a byte that is not safe goes out as %HH.
 * The name comes from the session manager, and a name that carries a newline
 * or an escape would forge a line of the log or move the cursor of the
 * terminal.
 */
static void
nvs_log_encode(char *buf, size_t len, const char *text)
{
	size_t o = 0;
	size_t i;

	for (i = 0; text[i] != '\0' && o + 4 < len; i++) {
		unsigned char c = (unsigned char)text[i];

		if (nvs_log_safe(c)) {
			buf[o++] = (char)c;
			continue;
		}
		(void)snprintf(buf + o, len - o, "%%%02X", c);
		o += 3;
	}
	buf[o] = '\0';
}

void
nvs_log_session(char *buf, size_t len, const struct nvs_session *session)
{
	char gid[48];
	char id[NVS_SESSION_ID_MAX * 4];

	if (session == NULL) {
		snprintf(buf, len, "nobody");
		return;
	}
	nvs_log_encode(id, sizeof(id), session->id);
	if (session->have_gid)
		snprintf(gid, sizeof(gid), " (gid %u)", session->gid);
	else
		gid[0] = '\0';
	if (session->vt < 0) {
		snprintf(buf, len, "uid %u%s session \"%s\"", session->uid,
		    gid, id);
		return;
	}
	snprintf(buf, len, "uid %u%s session \"%s\" vt %d", session->uid, gid,
	    id, session->vt);
}

void
nvs_log_started(struct nvs_log *log, const char *source_name)
{
	fprintf(log->out, NVS_LOG_PREFIX
	    "started: the grant follows the session in front (source %s)\n",
	    source_name);
	fflush(log->out);
}

void
nvs_log_change(struct nvs_log *log, enum nvs_change_kind kind,
    const struct nvs_session *from, const struct nvs_session *to)
{
	char fbuf[NVS_SESSION_ID_MAX + 96];
	char tbuf[NVS_SESSION_ID_MAX + 96];

	switch (kind) {
	case NVS_CHANGE_GRANTED:
		nvs_log_session(tbuf, sizeof(tbuf), to);
		fprintf(log->out, NVS_LOG_PREFIX "granted to %s\n", tbuf);
		break;
	case NVS_CHANGE_MOVED:
		nvs_log_session(fbuf, sizeof(fbuf), from);
		nvs_log_session(tbuf, sizeof(tbuf), to);
		fprintf(log->out, NVS_LOG_PREFIX "grant moved from %s to %s\n",
		    fbuf, tbuf);
		break;
	case NVS_CHANGE_REVOKED:
		nvs_log_session(fbuf, sizeof(fbuf), from);
		fprintf(log->out, NVS_LOG_PREFIX
		    "grant revoked: nobody is in front (was %s)\n", fbuf);
		break;
	case NVS_CHANGE_KEPT:
		nvs_log_session(tbuf, sizeof(tbuf), to);
		fprintf(log->out, NVS_LOG_PREFIX
		    "the session in front is %s; "
		    "the grant stays with the same credential\n", tbuf);
		break;
	}
	fflush(log->out);
}

void
nvs_log_error(struct nvs_log *log, const char *what, const char *why)
{
	if (why == NULL) {
		fprintf(log->out, NVS_LOG_PREFIX "%s\n", what);
	} else {
		fprintf(log->out, NVS_LOG_PREFIX "%s: %s\n", what, why);
	}
	fflush(log->out);
}
