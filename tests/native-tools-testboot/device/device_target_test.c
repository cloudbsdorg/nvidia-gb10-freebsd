/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * device_target_test.c - device_target.h on the host, with a scripted driver and a scripted compiler (a script that answers
 * "--sm 0" as nvptx-compile does, with the list of the targets it knows).  Every case runs in a process of its own (the helpers decide
 * once, and exit for a refused card or a skipped exercise), and the case judges what it printed and the status it ended with:
 *   a card gets the highest target the compiler knows that is not above its capability; a card between two targets the lower; a card
 *   newer than all of them the highest, and the output says so; a card older than all of them is refused by name with the lowest
 *   target; the suffix a stays only in the generation it was written for; an exercise of one generation is skipped by name on a lower
 *   target and runs on a higher one; without a compiler to ask the capability is used as it is, and the output says so.
 */
#include <sys/stat.h>
#include <sys/wait.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "device_target.h"

static int card_major = 8, card_minor = 6, init_fails;
static int failures;

CUresult
cuInit(unsigned int flags)
{
	(void)flags;
	return (init_fails ? CUDA_ERROR_NO_DEVICE : CUDA_SUCCESS);
}

CUresult
cuDeviceGet(CUdevice *dev, int ordinal)
{
	(void)ordinal;
	*dev = 0;
	return (CUDA_SUCCESS);
}

CUresult
cuDeviceGetAttribute(int *value, CUdevice_attribute attribute, CUdevice dev)
{
	(void)dev;
	*value = attribute == CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR ? card_major : card_minor;
	return (CUDA_SUCCESS);
}

enum { OUTPUT_BYTES = 2048, SCRIPT_BYTES = 512 };

#define UNORDERED_LIST "121 86 50 120 75 89"
#define COMPILER_LIST "50 52 53 60 61 62 70 72 75 80 86 89 90 100 103 120 121"

/* What a case does: retarget the text, or ask for a generation. */
struct scene {
	const char *name;
	int major, minor;
	const char *compiler_list;	/* the list the scripted compiler gives; NULL: no compiler at all */
	const char *ptx;		/* retarget this text, or */
	const char *requires_what;	/* ask for generation min_sm with this name */
	int min_sm;
	int driver_fails;
	const char *want_in_output;	/* a text the output must hold */
	const char *want_absent;	/* a text it must not hold */
	int want_status;
	int text_min;			/* the minimum the program states for the retargeted text (device_requires); 0: none */
	const char *compiler_path;	/* where the scripted compiler is, when not ./fake-nvptx-compile; NULL: the default */
	const char *want_file_absent;	/* a file the case must not have made (a command that a shell would have run) */
};

static void
write_compiler(const char *path, const char *list)
{
	char script[SCRIPT_BYTES], dir[SCRIPT_BYTES], *slash;
	FILE *f;

	snprintf(dir, sizeof(dir), "%s", path);
	slash = strrchr(dir, '/');
	if (slash != NULL) {
		*slash = '\0';
		mkdir(dir, 0755);
	}
	f = fopen(path, "w");

	/* a compiler that finds a descriptor above 2 open answers with no list: the program must not hand its descriptors on */
	snprintf(script, sizeof(script), "#!/bin/sh\nfor fd in 3 4 5 6 7 8 9; do\n\tif ( : >&$fd ) 2>/dev/null; then echo \"nvptx-compile: descriptor $fd is open\" >&2; exit 1; fi\ndone\n"
	    "echo \"nvptx-compile: the SM 0 is not known to the compiler; the SMs it knows are: %s\" >&2\nexit 1\n", list);
	if (f != NULL) {
		fputs(script, f);
		fclose(f);
		chmod(path, 0755);
	}
}

/* The body of a case, in the child. */
static void
play(const struct scene *s)
{
	char out[DEVICE_TARGET_TEXT];
	const char *text;

	card_major = s->major;
	card_minor = s->minor;
	init_fails = s->driver_fails;
	if (s->compiler_list != NULL) {
		write_compiler(s->compiler_path != NULL ? s->compiler_path : "./fake-nvptx-compile", s->compiler_list);
		setenv(DEVICE_COMPILER_VARIABLE, s->compiler_path != NULL ? s->compiler_path : "./fake-nvptx-compile", 1);
	} else {
		setenv(DEVICE_COMPILER_VARIABLE, "./no-such-compiler", 1);
	}
	if (s->requires_what != NULL) {
		device_requires(s->requires_what, s->min_sm, "the test says so");
		printf("RAN %s\n", s->requires_what);
		fflush(stdout);
		_exit(0);
	}
	if (s->text_min != 0)
		device_requires("text", s->text_min, "the test says so");
	text = device_ptx_text(s->ptx, out, sizeof(out));
	printf("TEXT[%s]\n", text != NULL ? text : "(null)");
	fflush(stdout);
	_exit(text != NULL ? 0 : 3);
}

static void
judge(const struct scene *s)
{
	char output[OUTPUT_BYTES] = "";
	int fd[2], status = -1;
	ssize_t got;
	pid_t pid;

	if (pipe(fd) != 0) {
		printf("FAIL %s: pipe() failed, the case did not run\n", s->name);
		failures++;
		return;
	}
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		close(fd[0]);
		dup2(fd[1], STDOUT_FILENO);
		close(fd[1]);
		play(s);
	}
	close(fd[1]);
	got = read(fd[0], output, sizeof(output) - 1);
	output[got > 0 ? got : 0] = '\0';
	close(fd[0]);
	if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status))
		status = -1;
	else
		status = WEXITSTATUS(status);
	if (s->want_file_absent != NULL && access(s->want_file_absent, F_OK) == 0) {
		printf("FAIL %s: a command in the path of the compiler ran (%s exists)\n", s->name, s->want_file_absent);
		failures++;
		unlink(s->want_file_absent);
		return;
	}
	if (status != s->want_status || (s->want_in_output != NULL && strstr(output, s->want_in_output) == NULL) ||
	    (s->want_absent != NULL && strstr(output, s->want_absent) != NULL)) {
		printf("FAIL %s: status %d (wanted %d), output:\n%s", s->name, status, s->want_status, output);
		failures++;
	} else {
		printf("ok   %s\n", s->name);
	}
}

#define T120 ".version 8.8\n.target sm_120\n.address_size 64\n"
#define T121A ".version 8.8\n.target sm_121a\n.address_size 64\n"

static const struct scene scenes[] = {
	{ "a list of targets that is not in order: the card gets the highest not above it", 12, 0, UNORDERED_LIST, T120, NULL, 0, 0, ".target sm_120\n", "sm_121", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a list of targets that is not in order: the lowest is the lowest, not the first", 4, 0, UNORDERED_LIST, T120, NULL, 0, 0,
	    "the lowest is sm_50", "TEXT[", 1, DEVICE_BASE_SM, NULL, NULL },
	{ "a list of targets that is not in order: the newest is the highest, not the last", 13, 0, UNORDERED_LIST, T120, NULL, 0, 0,
	    "the target is sm_121, the highest it knows", NULL, 0, DEVICE_BASE_SM, NULL, NULL },
	{ "the compiler is started with no descriptor above 2 open (its list is read: 8.7 has no target)", 8, 7, COMPILER_LIST, T120, NULL, 0, 0,
	    "the compiler has no target for: the target is sm_86", "could not be asked", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 8.6 gets sm_86", 8, 6, COMPILER_LIST, T120, NULL, 0, 0, "TEXT[.version 8.8\n.target sm_86\n.address_size 64\n]", "REFUSED", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 12.1 gets its own sm_121, and keeps the suffix a that the text has", 12, 1, COMPILER_LIST, T121A, NULL, 0, 0,
	    ".target sm_121a\n", NULL, 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 12.1 gets sm_121 for a text written for sm_120", 12, 1, COMPILER_LIST, T120, NULL, 0, 0, ".target sm_121\n", ".target sm_120", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 12.0 gets sm_120 WITHOUT the suffix for a text of sm_121a whose stated minimum is lower", 12, 0, COMPILER_LIST, T121A, NULL, 0, 0,
	    ".target sm_120\n", "120a", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 8.6 loses the suffix a of a text of generation 12", 8, 6, COMPILER_LIST, T121A, NULL, 0, 0, ".target sm_86\n", "86a", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 8.7 gets sm_86 and the output says there is no target for 8.7", 8, 7, COMPILER_LIST, T120, NULL, 0, 0,
	    "the compiler has no target for: the target is sm_86", "newer than any", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card of 13.0 gets the highest target the compiler knows and the output says the card is newer", 13, 0, COMPILER_LIST, T120, NULL, 0, 0,
	    "the target is sm_121, the highest it knows that the card can run (the card is newer than any it knows)", NULL, 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a card older than every target is refused by name, with the lowest target", 4, 0, COMPILER_LIST, T120, NULL, 0, 0,
	    "REFUSED: the card (compute capability 4.0) is older than every target of the compiler, the lowest is sm_50", "TEXT[", 1, DEVICE_BASE_SM, NULL, NULL },
	{ "a compiler that cannot be asked: the capability is used as it is, and the output says so", 8, 6, NULL, T120, NULL, 0, 0,
	    "could not be asked for its targets: the target is the capability of the card, sm_86", NULL, 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a driver that does not start keeps the text as the program wrote it, and says so", 8, 6, COMPILER_LIST, T120, NULL, 0, 1,
	    "the capability of the card is not known", "sm_86", 0, DEVICE_BASE_SM, NULL, NULL },
	{ "a text without a target line is kept", 8, 6, COMPILER_LIST, ".version 8.0\n", NULL, 0, 0, "TEXT[.version 8.0\n]", NULL, 0, DEVICE_BASE_SM, NULL, NULL },
	{ "an exercise of generation 90 is skipped by name on a card of 8.6", 8, 6, COMPILER_LIST, NULL, "hints", 90, 0,
	    "SKIPPED hints: it needs sm_90 (the test says so); the target of this card is sm_86", "RAN", DEVICE_SKIPPED, 0, NULL, NULL },
	{ "the same exercise runs on a card of 12.1", 12, 1, COMPILER_LIST, NULL, "hints", 90, 0, "RAN hints", "SKIPPED", 0, 0, NULL, NULL },
	{ "an exercise runs on the card that is exactly its generation", 9, 0, COMPILER_LIST, NULL, "hints", 90, 0, "RAN hints", "SKIPPED", 0, 0, NULL, NULL },
	{ "a text for sm_121a on a card of 12.0 with no stated minimum is skipped by name, never relabelled", 12, 0, COMPILER_LIST, T121A, NULL, 0, 0,
	    "SKIPPED: the text is for sm_121a and no lower target is stated for it; the target of this card is sm_120", "TEXT[", DEVICE_SKIPPED, 0, NULL, NULL },
	{ "a text for sm_89 on a card of 8.6 with no stated minimum is skipped by name", 8, 6, COMPILER_LIST, ".version 8.0\n.target sm_89\n", NULL, 0, 0,
	    "SKIPPED: the text is for sm_89 and no lower target is stated for it; the target of this card is sm_86", "TEXT[", DEVICE_SKIPPED, 0, NULL, NULL },
	{ "a text whose stated minimum (sm_89) is above a card of 8.6 is skipped by name", 8, 6, COMPILER_LIST, ".version 8.0\n.target sm_80\n", NULL, 0, 0,
	    "SKIPPED text: it needs sm_89 (the test says so)", "TEXT[", DEVICE_SKIPPED, 89, NULL, NULL },
	{ "a text for sm_120a on a card of 12.1 keeps the suffix (the card is not below the text)", 12, 1, COMPILER_LIST, ".version 8.0\n.target sm_120a\n", NULL, 0, 0,
	    ".target sm_121a\n", NULL, 0, 0, NULL, NULL },
	{ "a text with no target change needs no stated minimum", 12, 0, COMPILER_LIST, T120, NULL, 0, 0, ".target sm_120\n", "SKIPPED", 0, 0, NULL, NULL },
	{ "a compiler whose path has a space is run (its list is read: 8.7 has no target)", 8, 7, COMPILER_LIST, T120, NULL, 0, 0, "the compiler has no target for: the target is sm_86", "could not be asked", 0, DEVICE_BASE_SM, "./a dir with space/fake-nvptx-compile", NULL },
	{ "a compiler whose path has a semicolon is run as one file and no command of the path runs", 8, 7, COMPILER_LIST, T120, NULL, 0, 0, "the compiler has no target for: the target is sm_86",
	    "could not be asked", 0, DEVICE_BASE_SM, "./x;touch injected-by-the-path;/fake-nvptx-compile", "injected-by-the-path" },
};

/* The text that does not fit, the override and the dump are cases of their own: they set the environment of the process. */
static int
overrides(void)
{
	char small[8], out[DEVICE_TARGET_TEXT], file[64], line[128] = "";
	FILE *f;
	int status, bad = 0;
	pid_t pid;

	card_major = 8;
	card_minor = 6;
	setenv("DEVICE_PTX_SM", "75", 1);
	setenv(DEVICE_COMPILER_VARIABLE, "./fake-nvptx-compile", 1);
	write_compiler("./fake-nvptx-compile", COMPILER_LIST);
	device_requires("overrides", DEVICE_BASE_SM, "the test says so");
	bad += strstr(device_ptx_text(T120, out, sizeof(out)), ".target sm_75\n") == NULL;
	printf("%s DEVICE_PTX_SM wins over the card\n", bad ? "FAIL" : "ok  ");
	if (device_ptx_text(T120, small, sizeof(small)) != NULL) {
		puts("FAIL a text that does not fit is refused");
		bad++;
	} else {
		puts("ok   a text that does not fit is refused");
	}
	snprintf(file, sizeof(file), "device_target_test.%d.ptx", (int)getpid());
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		setenv("DEVICE_PTX_DUMP", file, 1);
		(void)device_ptx_text(T120, out, sizeof(out));
		_exit(99);
	}
	waitpid(pid, &status, 0);
	f = fopen(file, "r");
	if (f != NULL && fgets(line, sizeof(line), f) != NULL)
		line[strcspn(line, "\n")] = '\0';
	if (f != NULL)
		fclose(f);
	unlink(file);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || strcmp(line, ".version 8.8") != 0) {
		puts("FAIL the dump option writes the text and ends the program with status 0");
		bad++;
	} else {
		puts("ok   the dump option writes the text and ends the program with status 0");
	}
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		setenv("DEVICE_PTX_DUMP", "/no-such-directory/x.ptx", 1);
		(void)device_ptx_text(T120, out, sizeof(out));
		_exit(99);
	}
	waitpid(pid, &status, 0);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 1) {
		puts("FAIL a dump that cannot be written ends the program with status 1");
		bad++;
	} else {
		puts("ok   a dump that cannot be written ends the program with status 1");
	}
	unsetenv("DEVICE_PTX_SM");
	return (bad);
}

int
main(void)
{
	unsetenv("DEVICE_PTX_SM");
	unsetenv("DEVICE_PTX_DUMP");
	for (size_t i = 0; i < sizeof(scenes) / sizeof(*scenes); i++)
		judge(&scenes[i]);
	failures += overrides();
	unlink("fake-nvptx-compile");
	printf("device_target_test: %s\n", failures ? "FAILED" : "PASS");
	return (failures != 0);
}
