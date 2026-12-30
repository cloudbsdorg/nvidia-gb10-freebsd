/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_fault_test.c - the failure paths of device_math_coherence.c, on the host, with no card and no library of ours.
 *
 * The driver calls the exercises make are answered by coherence_stand_in.c, which counts what is made and let go (contexts, modules,
 * pinned blocks, device allocations) and PLAYS the two kernels on the memory the exercise gives it.  So a run without a fault passes the
 * checks of the exercise, and a run with a fault fails for the fault and for nothing else:
 *
 *   control   each exercise runs with no fault: it must pass, its kernel must have been played, nothing may be held afterwards.  The
 *             driver calls it made are counted: that count is the number of steps below, not a number written here.
 *   faults    a launch with an empty grid, a thread that cannot be started: the exercise must fail, say so in the sentence that
 *             names that fault, and have let go of everything it made.
 *   steps     the driver call number 1, 2, ... up to the counted number fails: the exercise must fail, show the call that failed with
 *             its error, and have let go of everything it made.
 * After every run: every kind of what was held is back to zero, no release was made of what was not held, and no worker thread is
 * left (the exercise says so itself).  Built with the address and the thread sanitizers by coherence_fault_test.sh, so a worker that
 * uses the frame of a function that has returned, or a release that is made twice, is a report; the script also runs mutants of the
 * exercises (a fault ignored, a failure not shown, a release left out), and each must be caught.
 *
 * usage: coherence_fault_test            (the control and every case)
 *        coherence_fault_test control    (the control only)
 */
#include <cuda.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "device_math.h"

#include "coherence_stand_in.h"

enum {
	OUTPUT_BYTES = 1 << 16,
	EXERCISES = 2,
	FAULTS = 2
};

#define FAULT_VARIABLE "DEVICE_COHERENCE_FAULT"

struct fault_case {
	const char *name;	/* the fault of the exercise ("launch", "thread") or NULL for a failing driver call */
	const char *sentence;	/* the sentence of the exercise that names the fault; NULL: the line of the failing call */
};

static const char *const exercises[EXERCISES] = { "sysatomic", "sysflag" };
static const struct fault_case faults[FAULTS] = {
	{ "launch", "cuLaunchKernel(" },
	{ "thread", "the CPU thread could not be started" },
};

static char output[OUTPUT_BYTES];

static int
held_something(void)
{
	return (atomic_load(&made_contexts) != 0 || atomic_load(&made_modules) != 0 || atomic_load(&made_hosts) != 0 ||
	    atomic_load(&made_allocs) != 0 || atomic_load(&stand_in_bad_releases) != 0);
}

/* The exercise, with what it prints kept in output: its status. */
static int
run_captured(const char *exercise)
{
	FILE *tmp = tmpfile();
	int saved, status;
	size_t got = 0;

	if (tmp == NULL)
		return (-1);
	fflush(stdout);
	saved = dup(STDOUT_FILENO);
	dup2(fileno(tmp), STDOUT_FILENO);
	status = coherence_exercise(exercise);
	fflush(stdout);
	dup2(saved, STDOUT_FILENO);
	close(saved);
	rewind(tmp);
	got = fread(output, 1, sizeof(output) - 1, tmp);
	output[got] = '\0';
	fclose(tmp);
	return (status);
}

static void
reset_stand_in(int fail_at)
{
	stand_in_calls = 0;
	stand_in_fail_at = fail_at;
	stand_in_failed_call = NULL;
	atomic_store(&stand_in_played_count, 0);
	atomic_store(&stand_in_played_exchange, 0);
}

/* The next line of the text, or NULL at its end. */
static const char *
next_line(const char *line)
{
	const char *end = strchr(line, '\n');

	return (end != NULL && end[1] != '\0' ? end + 1 : NULL);
}

/* A line of the exercise's output that starts with the prefix and ends with the error the stand-in gives. */
static int
has_failed_line(const char *prefix)
{
	for (const char *line = output; line != NULL; line = next_line(line)) {
		const char *end = strchr(line, '\n');
		size_t length = end != NULL ? (size_t)(end - line) : strlen(line);

		if (strncmp(line, prefix, strlen(prefix)) == 0 && length >= strlen(STAND_IN_ERROR) &&
		    strncmp(line + length - strlen(STAND_IN_ERROR), STAND_IN_ERROR, strlen(STAND_IN_ERROR)) == 0)
			return (1);
	}
	return (0);
}

static int
shows_failed_call(const char *call)
{
	char start[128];

	snprintf(start, sizeof(start), "%s(", call);
	return (has_failed_line(start));
}

static int
shows_fault(const struct fault_case *fault)
{
	if (strcmp(fault->name, "launch") == 0)
		return (has_failed_line(fault->sentence));
	return (strstr(output, fault->sentence) != NULL);
}

static void
print_state(const char *what, const char *exercise, int status)
{
	printf("%s: %s returned %d (contexts %d, modules %d, pinned %d, allocations %d, bad releases %d, calls %d)\n", what, exercise, status,
	    atomic_load(&made_contexts), atomic_load(&made_modules), atomic_load(&made_hosts), atomic_load(&made_allocs),
	    atomic_load(&stand_in_bad_releases), stand_in_calls);
}

/* What every run must leave: nothing held, nothing released that was not made. */
static int
check_released(const char *what, const char *exercise)
{
	if (held_something()) {
		printf("FAIL %s: %s did not let go of what it made, or let go of what it had not made\n", what, exercise);
		return (1);
	}
	return (0);
}

/* The run without a fault: it passes, its kernel was played, nothing is held.  The calls it made are counted into *calls. */
static int
control_case(const char *exercise, int *calls)
{
	int status, bad = 0, played_exchange = strcmp(exercise, "sysflag") == 0;

	reset_stand_in(FAIL_NONE);
	unsetenv(FAULT_VARIABLE);
	status = run_captured(exercise);
	print_state("control", exercise, status);
	fputs(output, stdout);
	if (status != 0) {
		printf("FAIL control: %s failed with no fault\n", exercise);
		bad = 1;
	}
	if ((played_exchange ? atomic_load(&stand_in_played_exchange) : atomic_load(&stand_in_played_count)) != 1) {
		printf("FAIL control: the kernel of %s was not played once\n", exercise);
		bad = 1;
	}
	*calls = stand_in_calls;
	return (bad | check_released("control", exercise));
}

static int
fault_case(const struct fault_case *fault, const char *exercise)
{
	int status, bad = 0;

	reset_stand_in(FAIL_NONE);
	setenv(FAULT_VARIABLE, fault->name, 1);
	status = run_captured(exercise);
	unsetenv(FAULT_VARIABLE);
	print_state(fault->name, exercise, status);
	if (status == 0) {
		printf("FAIL %s: %s passed with a fault\n", fault->name, exercise);
		bad = 1;
	}
	if (!shows_fault(fault)) {
		printf("FAIL %s: %s does not say, in its own sentence (%s), that this is what failed\n", fault->name, exercise, fault->sentence);
		bad = 1;
	}
	return (bad | check_released(fault->name, exercise));
}

static int
step_case(const char *exercise, int step)
{
	int status, bad = 0;

	reset_stand_in(step);
	unsetenv(FAULT_VARIABLE);
	status = run_captured(exercise);
	print_state("step", exercise, status);
	if (stand_in_failed_call == NULL) {
		printf("FAIL step %d: %s never made the call that was to fail (%d calls)\n", step, exercise, stand_in_calls);
		return (1);
	}
	if (status == 0) {
		printf("FAIL step %d: %s passed when %s failed\n", step, exercise, stand_in_failed_call);
		bad = 1;
	}
	if (!shows_failed_call(stand_in_failed_call)) {
		printf("FAIL step %d: %s does not show the failure of %s\n", step, exercise, stand_in_failed_call);
		bad = 1;
	}
	return (bad | check_released("step", exercise));
}

int
main(int argc, char **argv)
{
	int calls[EXERCISES], bad = 0, planned = 0;

	/* the target of the module is the one of the capability named here: the driver is not asked, and no counted call is spent on it */
	setenv("DEVICE_PTX_SM", "121", 1);

	for (int i = 0; i < EXERCISES; i++)
		bad |= control_case(exercises[i], &calls[i]);
	if (argc > 1 && strcmp(argv[1], "control") == 0)
		return (bad);
	for (int i = 0; i < EXERCISES; i++)
		planned += 1 + FAULTS + calls[i];
	printf("planned %d cases (%d driver calls of %s, %d of %s)\n", planned, calls[0], exercises[0], calls[1], exercises[1]);
	for (int i = 0; i < EXERCISES; i++) {
		for (int f = 0; f < FAULTS; f++)
			bad |= fault_case(&faults[f], exercises[i]);
		for (int step = 1; step <= calls[i]; step++)
			bad |= step_case(exercises[i], step);
	}
	return (bad);
}
