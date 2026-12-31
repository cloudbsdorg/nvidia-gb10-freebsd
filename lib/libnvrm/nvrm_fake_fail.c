/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_fail.c - NVRM_FAKE_FAIL is a comma separated list of names.  An
 * unknown name refuses every open of the fake backend, loudly (stderr and
 * NVRM_E_INVAL), and a name that was asked for and never happened is
 * reported when the backend closes: a run that asked for an injection and
 * got none never looks clean.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_fake_priv.h"

static const char *const known[] = {
	"open", "version", "list", "nogpu", "gpu_open", "limit", "processes",
	"monitor", "chancreate", "nocopygraphics", "stall", "submit",
	"freebusy", "noevent",
};
enum { KNOWN = sizeof(known) / sizeof(known[0]), NAME_MAX_BYTES = 32 };

static unsigned char fired[KNOWN], reported[KNOWN];
static char session[256];	/* the list the flags belong to */
static int exit_hook;
static int open_backends;	/* the fake backends open now */

static int
known_index(const char *name, size_t len)
{
	unsigned i;

	for (i = 0; i < KNOWN; i++)
		if (strlen(known[i]) == len && strncmp(known[i], name, len) == 0)
			return ((int)i);
	return (-1);
}

/* Is `name` in the list?  (Asking is not firing.) */
int
nvrm_fake_fail_asked(const char *name)
{
	const char *p = getenv("NVRM_FAKE_FAIL"), *q;
	size_t len = strlen(name);

	for (; p != NULL && *p != '\0'; p = *q == ',' ? q + 1 : q) {
		q = p + strcspn(p, ",");
		if ((size_t)(q - p) == len && strncmp(p, name, len) == 0)
			return (1);
	}
	return (0);
}

/* The injection happens now: asked for, and noted as fired. */
int
nvrm_fake_fail(const char *name)
{
	int i;

	if (!nvrm_fake_fail_asked(name))
		return (0);
	i = known_index(name, strlen(name));
	if (i >= 0)
		fired[i] = 1;
	return (1);
}

/* At open: refuse an unknown name; forget what fired before. */
int
nvrm_fake_fail_check(char *err, size_t errlen)
{
	const char *p = getenv("NVRM_FAKE_FAIL"), *q;

	/* a new list is a new session: what fired and was said before is
	 * forgotten; the same list opened again (a second backend of one
	 * program) keeps its flags */
	if (strncmp(session, p != NULL ? p : "", sizeof(session)) != 0) {
		memset(fired, 0, sizeof(fired));
		memset(reported, 0, sizeof(reported));
		snprintf(session, sizeof(session), "%s", p != NULL ? p : "");
	}
	if (!exit_hook) {
		exit_hook = 1;
		(void)atexit(nvrm_fake_fail_report);
	}
	for (; p != NULL && *p != '\0'; p = *q == ',' ? q + 1 : q) {
		q = p + strcspn(p, ",");
		if (q != p && known_index(p, (size_t)(q - p)) < 0) {
			snprintf(err, errlen, "fake backend: NVRM_FAKE_FAIL "
			    "names \"%.*s\", which is not an injection (the "
			    "names: open version list nogpu gpu_open limit "
			    "processes monitor chancreate nocopygraphics stall "
			    "submit freebusy)", (int)(q - p), p);
			fprintf(stderr, "nvrm fake: %s\n", err);
			return (NVRM_E_INVAL);
		}
		if (*q != ',')
			break;
	}
	return (NVRM_OK);
}

/* At close: every name that was asked for and never happened. */
void
nvrm_fake_fail_report(void)
{
	unsigned i;

	for (i = 0; i < KNOWN; i++)
		if (nvrm_fake_fail_asked(known[i]) && !fired[i] && !reported[i]) {
			reported[i] = 1;
			fprintf(stderr, "nvrm fake: NVRM_FAKE_FAIL=%s was asked "
			    "for and never happened in this run\n", known[i]);
		}
}

/* A backend closed: the names that never happened are said when the last one
 * goes (a name may still fire in the one that is left), and again at the exit
 * of the process, which a program that never closes reaches. */
void
nvrm_fake_fail_closed(void)
{
	if (open_backends > 0)
		open_backends--;
	if (open_backends == 0) {
		nvrm_fake_progress_stop();
		nvrm_fake_fail_report();
	}
}

/* The open succeeded. */
void
nvrm_fake_fail_opened(void)
{
	open_backends++;
}
