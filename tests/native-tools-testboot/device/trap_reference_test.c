/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * trap_reference_test.c - the verdict of trap_reference.cu (trap_reference.h), on the host.  The program is meant to settle the error code
 * of trap and brkpt under NVIDIA's CUDA, so its status must be right: a table of (mode, launch result, synchronization result) and the
 * status each must give, with the result numbers of the runtime (0 success, 9 invalid configuration, 719 launch failure, 2 out of memory).
 * The old status (the launch taken from cudaGetLastError alone and the control judged by the synchronization alone) is held here as
 * old_status, and the table has the row where it was wrong: a control whose launch was refused ended 0.
 */
#include <stdio.h>

#include "trap_reference.h"

enum { OK = 0, BAD = 1, CONFIG = 9, OOM = 2, LAUNCH_FAILURE = 719 };

/* What trap_reference.cu returned before: the control by the synchronization alone, the others by launch and synchronization. */
static int
old_status(int is_control, int launched, int synced)
{
	return (is_control ? synced != 0 : (launched != 0 || synced == 0));
}

static const struct {
	const char *what;
	int is_control, launched, synced, want;
} rows[] = {
	{ "control completes", 1, OK, OK, OK },
	{ "control: the launch was refused (the synchronization then says success)", 1, CONFIG, OK, BAD },
	{ "control: an exception", 1, OK, LAUNCH_FAILURE, BAD },
	{ "trap: the exception", 0, OK, LAUNCH_FAILURE, OK },
	{ "trap: it completed (no trap)", 0, OK, OK, BAD },
	{ "trap: the launch was refused", 0, CONFIG, OK, BAD },
	{ "trap: the launch was refused and the synchronization failed too", 0, CONFIG, LAUNCH_FAILURE, BAD },
	{ "brkpt: any error at the synchronization", 0, OK, OOM, OK },
	{ "brkpt: it completed", 0, OK, OK, BAD },
};

int
main(void)
{
	int bad = 0, old_wrong = 0;

	for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) {
		int got = reference_status(rows[i].is_control, rows[i].launched, rows[i].synced);

		printf("%s %s (status %d, want %d)\n", got == rows[i].want ? "ok  " : "FAIL", rows[i].what, got, rows[i].want);
		bad += got != rows[i].want;
		old_wrong += old_status(rows[i].is_control, rows[i].launched, rows[i].synced) != rows[i].want;
	}
	/* the old status is wrong on the row this test was written for (a control whose launch was refused ended 0); if it were not, the
	 * table would prove nothing */
	printf("%s the old status is wrong on the control whose launch was refused (%d row of the table)\n",
	    old_wrong == 1 && old_status(1, CONFIG, OK) == OK ? "ok  " : "FAIL", old_wrong);
	bad += !(old_wrong == 1 && old_status(1, CONFIG, OK) == OK);
	return (bad != 0);
}
