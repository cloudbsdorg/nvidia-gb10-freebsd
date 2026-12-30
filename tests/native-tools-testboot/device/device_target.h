/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * device_target.h - the target of the PTX of a device program (#3071): the program asks the card for its compute capability and builds
 * for that, with no card name and no list of its own.  The only list is the compiler's: nvptx-compile (CUDA_NATIVE_PTX_COMPILER, else
 * the one in the PATH) names the targets it knows when it is asked for one it does not (--sm 0).  The target of a card is
 *
 *   - the highest target the compiler knows that is not above the capability of the card (a card between two targets gets the lower
 *     one; a card newer than every target the compiler knows gets the highest, and the output says so);
 *   - a card older than every target the compiler knows is refused by name, with the lowest target the compiler knows.
 *
 * A program's text names a target (.target sm_120, or sm_121a): it is the generation the text was written for, and it is rewritten to
 * the target of the card.  The suffix a (arch specific) stays when the program has it and the card is of the same major generation.  An
 * exercise that exists for one generation only says so with device_requires(min_sm, why): on a card whose target is lower it is
 * SKIPPED by name (exit status DEVICE_SKIPPED, which the kit records as skipped, not as a failure), and the reason is printed.
 *
 * DEVICE_PTX_SM (a number such as 86) names the capability without a card, and DEVICE_PTX_DUMP=FILE writes the module text that would
 * be loaded to FILE and ends the program with status 0 (1 when the file cannot be written): the rows of a generation are then judged by
 * the compiler alone (nvptx-compile --sm N).  The driver still has to initialise unless DEVICE_PTX_SM is set.
 * Without a compiler to ask (none in the PATH) the capability of the card is used as it is, and the output says that no list was had.
 */
#ifndef DEVICE_TARGET_H
#define DEVICE_TARGET_H

#include <cuda.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	DEVICE_TARGET_TEXT = 8192,
	DEVICE_CC_MAJOR_UNIT = 10,
	DEVICE_KNOWN_SMS = 64,
	DEVICE_SKIPPED = 77,	/* the exit status of a program that does not run on this card: the kit records it as skipped */
	DEVICE_REFUSED = 1,
	DEVICE_LIST_BYTES = 4096
};

/* The compiler's own words before its list of targets (nvptx-compile --sm 0 says "...the SMs it knows are: 50 52 ..."). */
#define DEVICE_LIST_MARK "the SMs it knows are:"
#define DEVICE_COMPILER_VARIABLE "CUDA_NATIVE_PTX_COMPILER"
#define DEVICE_COMPILER_DEFAULT "nvptx-compile"
#define DEVICE_UNKNOWN_SM "0"

struct device_target {
	int decided;		/* the choice has been made */
	int capability;		/* major * 10 + minor of the card; 0 when it is not known */
	int sm;			/* the target chosen, 0 when none is: the card is refused or its capability is not known */
	int known[DEVICE_KNOWN_SMS], nknown;
};

static inline struct device_target *
device_target_state(void)
{
	static struct device_target state;

	return (&state);
}

/* The compute capability as major * 10 + minor: DEVICE_PTX_SM, or the first device's; 0 when neither is known. */
static inline int
device_capability(void)
{
	const char *forced = getenv("DEVICE_PTX_SM");
	CUdevice dev;
	int major = 0, minor = 0;

	if (forced != NULL && forced[0] != '\0')
		return (atoi(forced));
	if (cuInit(0) != CUDA_SUCCESS || cuDeviceGet(&dev, 0) != CUDA_SUCCESS)
		return (0);
	if (cuDeviceGetAttribute(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, dev) != CUDA_SUCCESS ||
	    cuDeviceGetAttribute(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, dev) != CUDA_SUCCESS)
		return (0);
	return (major * DEVICE_CC_MAJOR_UNIT + minor);
}

/* The targets the compiler knows, in the order it names them: how many (0 when the compiler cannot be asked). */
static inline int
device_compiler_targets(int *known, int max)
{
	const char *compiler = getenv(DEVICE_COMPILER_VARIABLE);
	char command[DEVICE_LIST_BYTES], answer[DEVICE_LIST_BYTES];
	size_t got;
	const char *p;
	FILE *pipe;
	int n = 0;

	snprintf(command, sizeof(command), "%s --sm " DEVICE_UNKNOWN_SM " < /dev/null 2>&1",
	    compiler != NULL && compiler[0] != '\0' ? compiler : DEVICE_COMPILER_DEFAULT);
	pipe = popen(command, "r");
	if (pipe == NULL)
		return (0);
	got = fread(answer, 1, sizeof(answer) - 1, pipe);
	(void)pclose(pipe);
	answer[got] = '\0';
	p = strstr(answer, DEVICE_LIST_MARK);
	if (p == NULL)
		return (0);
	for (p += strlen(DEVICE_LIST_MARK); n < max; ) {
		char *end;
		long value = strtol(p, &end, 10);

		if (end == p)
			break;
		known[n++] = (int)value;
		p = end;
	}
	return (n);
}

/*
 * Decide the target of this program once: from the capability of the card and the list of the compiler.  Prints one line that says what
 * was chosen and why when it is not the capability itself, and one that refuses a card older than every target.  Returns the target,
 * 0 when the capability is not known (the text is then kept as the program wrote it).  Exits with DEVICE_REFUSED for a refused card.
 */
static inline int
device_target_sm(void)
{
	struct device_target *t = device_target_state();
	int i;

	if (t->decided)
		return (t->sm);
	t->decided = 1;
	t->capability = device_capability();
	if (t->capability == 0) {
		printf("device_target: the capability of the card is not known (the driver did not answer): the text keeps the target the "
		    "program wrote\n");
		return (0);
	}
	t->nknown = device_compiler_targets(t->known, DEVICE_KNOWN_SMS);
	if (t->nknown == 0) {
		t->sm = t->capability;
		printf("device_target: the compiler could not be asked for its targets: the target is the capability of the card, sm_%d\n",
		    t->sm);
		return (t->sm);
	}
	for (i = 0; i < t->nknown; i++)
		if (t->known[i] <= t->capability && t->known[i] > t->sm)
			t->sm = t->known[i];
	if (t->sm == 0) {
		printf("device_target: REFUSED: the card (compute capability %d.%d) is older than every target of the compiler, the lowest "
		    "is sm_%d\n", t->capability / DEVICE_CC_MAJOR_UNIT, t->capability % DEVICE_CC_MAJOR_UNIT, t->known[0]);
		exit(DEVICE_REFUSED);
	}
	if (t->sm != t->capability)
		printf("device_target: the card is compute capability %d.%d, which the compiler has no target for: the target is sm_%d, "
		    "the highest it knows that the card can run%s\n", t->capability / DEVICE_CC_MAJOR_UNIT,
		    t->capability % DEVICE_CC_MAJOR_UNIT, t->sm, t->capability > t->known[t->nknown - 1] ? " (the card is newer than any it knows)" : "");
	return (t->sm);
}

/*
 * An exercise that exists for one generation: on a card whose target is below min_sm it does not run, it is skipped by name, with the
 * reason, and the program ends with DEVICE_SKIPPED.  Without a known capability it runs (the driver will say).
 */
static inline void
device_requires(const char *what, int min_sm, const char *why)
{
	int sm = device_target_sm();

	if (sm != 0 && sm < min_sm) {
		printf("SKIPPED %s: it needs sm_%d (%s); the target of this card is sm_%d\n", what, min_sm, why, sm);
		fflush(stdout);
		exit(DEVICE_SKIPPED);
	}
}

/*
 * The text of ptx with its .target line set to the target of the card.  Writes into out (size bytes); returns out, or NULL when the
 * text does not fit.  With DEVICE_PTX_DUMP=FILE it writes the text to FILE and exits 0.
 */
static inline const char *
device_ptx_text(const char *ptx, char *out, size_t size)
{
	static const char mark[] = ".target sm_";
	const char *line = strstr(ptx, mark);
	const char *end;
	int sm = device_target_sm(), wanted_major, n;
	char suffix[2] = "";

	if (line == NULL || sm == 0) {
		n = snprintf(out, size, "%s", ptx);
	} else {
		end = line + sizeof(mark) - 1;
		wanted_major = atoi(end) / DEVICE_CC_MAJOR_UNIT;
		while (*end >= '0' && *end <= '9')
			end++;
		if ((*end == 'a' || *end == 'f') && wanted_major == sm / DEVICE_CC_MAJOR_UNIT)
			suffix[0] = *end;
		if (*end == 'a' || *end == 'f')
			end++;
		n = snprintf(out, size, "%.*s.target sm_%d%s%s", (int)(line - ptx), ptx, sm, suffix, end);
	}
	if (n < 0 || (size_t)n >= size)
		return (NULL);
	if (getenv("DEVICE_PTX_DUMP") != NULL && getenv("DEVICE_PTX_DUMP")[0] != '\0') {
		FILE *file = fopen(getenv("DEVICE_PTX_DUMP"), "w");

		if (file == NULL || fputs(out, file) == EOF || fclose(file) != 0)
			exit(1);
		exit(0);
	}
	return (out);
}

#endif
