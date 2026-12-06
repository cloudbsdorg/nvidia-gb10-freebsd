/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fault_test.c - the failure paths of the decision core that need a seam:
 * a failing allocation, a failing fdopen, and the bounds of a run.  The
 * library is built with GPUDECIDE_FAULT_INJECT, GPUDECIDE_MAX_DEVICES=2 and
 * GPUDECIDE_MAX_PROVIDERS=1 (tests/gpu_decide_test.sh), so an oversized run
 * needs no hundred-device fixture.
 *
 * The program takes the directory of the fixtures.  Every check prints "ok"
 * or "FAIL"; the exit status is the number of failures.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <gpudecide/gpudecide.h>

#include "fault_calloc.h"

#define FIXTURE_PATH_MAX	1024
#define FD_SCAN_MAX		64

static int failures;
static int fdopen_fails;

/* The fdopen seam of the library: it fails on demand with EMFILE. */
FILE *
gpudecide_test_fdopen(int fd, const char *mode)
{
	if (fdopen_fails) {
		errno = EMFILE;
		return (NULL);
	}
	return (fdopen(fd, mode));
}

static void
check(int cond, const char *name)
{
	if (cond)
		printf("ok   %s\n", name);
	else {
		printf("FAIL %s\n", name);
		failures++;
	}
}

/* How many of the first descriptors are open. */
static int
open_fds(void)
{
	int fd, n = 0;

	for (fd = 0; fd < FD_SCAN_MAX; fd++) {
		if (fcntl(fd, F_GETFD) != -1)
			n++;
	}
	return (n);
}

#ifndef FAULT_NO_PCICONF
static int
run_file(const char *dir, const char *file, struct gpudecide_run *run)
{
	struct gpudecide_config cfg;
	char path[FIXTURE_PATH_MAX];

	snprintf(path, sizeof(path), "%s/%s", dir, file);
	memset(&cfg, 0, sizeof(cfg));
	cfg.arch = GPUDECIDE_ARCH_ARM64;
	cfg.input_path = path;
	return (gpudecide_run(&cfg, run));
}

/* More devices than the bound: the run fails closed, never truncates. */
static void
case_too_many_devices(const char *dir)
{
	struct gpudecide_run run;
	int rc;

	rc = run_file(dir, "seven.txt", &run);
	check(rc == -1, "too many devices: the run fails");
	check(run.error == E2BIG, "too many devices: the error is E2BIG");
	check(run.exit_code == GPUDECIDE_EXIT_NO_LOOK,
	    "too many devices: exit code 4");
	check(strstr(run.error_text, "too many devices") != NULL,
	    "too many devices: the text says so");
	gpudecide_run_free(&run);
}

/* More claiming providers than the bound: a provider_error, not a pick
 * among a truncated list. */
static void
case_too_many_providers(const char *dir)
{
	struct gpudecide_run run;

	if (run_file(dir, "supported.txt", &run) != 0) {
		check(0, "too many providers: the run");
		return;
	}
	check(strcmp(run.devices[0].decision, GPUDECIDE_PROVIDER_ERROR) == 0,
	    "too many providers: the decision is provider_error");
	check(strstr(run.devices[0].reason, strerror(E2BIG)) != NULL,
	    "too many providers: the reason names E2BIG");
	check(run.devices[0].backend == NULL,
	    "too many providers: no backend is bound");
	gpudecide_run_free(&run);
}

/* The Nth allocation fails: the run says ENOMEM and exits 4, never drops
 * the warnings and reports a decision. */
static void
case_calloc_fails(const char *dir)
{
	struct gpudecide_run run;
	int at, rc;
	char name[96];

	/* decorated.txt carries a warning (the decorator), so it makes two
	 * allocations: the device list and the warnings of the device. */
	for (at = 1; at <= 2; at++) {
		calloc_calls = 0;
		calloc_fail_at = at;
		rc = run_file(dir, "decorated.txt", &run);
		calloc_fail_at = 0;
		snprintf(name, sizeof(name), "calloc %d fails: the run fails", at);
		check(rc == -1, name);
		snprintf(name, sizeof(name), "calloc %d fails: ENOMEM", at);
		check(run.error == ENOMEM, name);
		snprintf(name, sizeof(name), "calloc %d fails: exit code 4", at);
		check(run.exit_code == GPUDECIDE_EXIT_NO_LOOK, name);
		gpudecide_run_free(&run);
	}
	calloc_calls = 0;
	rc = run_file(dir, "decorated.txt", &run);
	check(rc == 0 && calloc_calls == 2,
	    "calloc: a run that allocates twice is the two the cases fail");
	gpudecide_run_free(&run);
}

/* fdopen fails on the pipe of the real pciconf: no descriptor stays open
 * and the child is reaped. */
static void
case_fdopen_fails(void)
{
	struct gpudecide_config cfg;
	struct gpudecide_run run;
	int before, after, rc;
	int reaped_none;

	memset(&cfg, 0, sizeof(cfg));
	cfg.arch = GPUDECIDE_ARCH_ARM64;
	before = open_fds();
	fdopen_fails = 1;
	rc = gpudecide_run(&cfg, &run);
	fdopen_fails = 0;
	check(rc == -1, "fdopen fails: the run fails");
	check(run.error == EMFILE, "fdopen fails: the error is the one of fdopen");
	check(run.exit_code == GPUDECIDE_EXIT_NO_LOOK,
	    "fdopen fails: exit code 4");
	gpudecide_run_free(&run);
	after = open_fds();
	check(after == before, "fdopen fails: no descriptor is left open");
	reaped_none = (waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD);
	check(reaped_none, "fdopen fails: the child is reaped");
}

#else
/* The command of the device list cannot be started. */
static void
case_no_pciconf(void)
{
	struct gpudecide_config cfg;
	struct gpudecide_run run;
	int before, rc;

	memset(&cfg, 0, sizeof(cfg));
	cfg.arch = GPUDECIDE_ARCH_ARM64;
	before = open_fds();
	rc = gpudecide_run(&cfg, &run);
	check(rc == -1, "no pciconf: the run fails");
	check(run.exit_code == GPUDECIDE_EXIT_NO_LOOK, "no pciconf: exit code 4");
	check(run.error != 0, "no pciconf: an error is set");
	gpudecide_run_free(&run);
	check(open_fds() == before, "no pciconf: no descriptor is left open");
}
#endif

int
main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: fault_test fixture-dir\n");
		return (2);
	}
#ifdef FAULT_NO_PCICONF
	case_no_pciconf();
#else
	case_too_many_devices(argv[1]);
	case_too_many_providers(argv[1]);
	case_calloc_fails(argv[1]);
	case_fdopen_fails();
#endif
	printf("failures: %d\n", failures);
	return (failures);
}
