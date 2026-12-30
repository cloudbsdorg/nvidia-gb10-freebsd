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
 * the target of the card only when the program states a minimum with device_requires (without one, the text's own target is its minimum:
 * a card below it skips the exercise by name).  The suffix a (arch specific) stays when the card is of the same major generation and
 * not below the target the text names.  An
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

#include <sys/types.h>
#include <sys/wait.h>

#include <cuda.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
	DEVICE_TARGET_TEXT = 8192,
	DEVICE_CC_MAJOR_UNIT = 10,
	DEVICE_KNOWN_SMS = 64,
	DEVICE_BASE_SM = 75,	/* the lowest target of the chip tables: what an exercise of no particular generation states as its minimum */
	DEVICE_SKIPPED = 77,	/* the exit status of a program that does not run on this card: the kit records it as skipped */
	DEVICE_REFUSED = 1,
	DEVICE_LIST_BYTES = 4096,
	DEVICE_EXEC_FAILED = 127
};

/* The compiler's own words before its list of targets (nvptx-compile --sm 0 says "...the SMs it knows are: 50 52 ..."). */
#define DEVICE_LIST_MARK "the SMs it knows are:"
#define DEVICE_COMPILER_VARIABLE "CUDA_NATIVE_PTX_COMPILER"
#define DEVICE_COMPILER_DEFAULT "nvptx-compile"
#define DEVICE_UNKNOWN_SM "0"

struct device_target {
	int decided;		/* the choice has been made */
	int capability;		/* major * 10 + minor of the card; 0 when it is not known */
	int required;		/* the lowest target the program says its exercise runs on (device_requires); 0: none was said */
	int sm;			/* the target chosen, 0 when none is: the card is refused or its capability is not known */
	int known[DEVICE_KNOWN_SMS], nknown;
};

/*
 * One state for the whole program: a program is several files (device_math.c and its coherence, scalar and warp files), and a static
 * local of an inline function would give each file a state of its own, so that the minimum the main file states would not be seen by the
 * file that loads the text.  The weak definition is merged by the linker into one object.
 */
#ifdef __cplusplus
extern "C" {
#endif
__attribute__((weak)) struct device_target device_target_shared;
#ifdef __cplusplus
}
#endif

static inline struct device_target *
device_target_state(void)
{
	return (&device_target_shared);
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

/*
 * Run the compiler without a shell and collect what it prints (stdout and stderr): the path of the compiler comes from the environment
 * and the kit runs as root, so it is an argument of exec, never text of a command line.  Returns the bytes read.
 */
static inline size_t
device_compiler_answer(const char *compiler, char *answer, size_t size)
{
	int fd[2], null, status;
	size_t got = 0;
	ssize_t n;
	pid_t pid;

	if (pipe(fd) != 0)
		return (0);
	pid = fork();
	if (pid < 0) {
		close(fd[0]);
		close(fd[1]);
		return (0);
	}
	if (pid == 0) {
		null = open("/dev/null", O_RDONLY);
		if (null < 0 || dup2(null, STDIN_FILENO) < 0 || dup2(fd[1], STDOUT_FILENO) < 0 || dup2(fd[1], STDERR_FILENO) < 0)
			_exit(DEVICE_EXEC_FAILED);
		/* the compiler gets descriptors 0, 1 and 2 and nothing else of ours */
		close(fd[0]);
		if (fd[1] > STDERR_FILENO)
			close(fd[1]);
		if (null > STDERR_FILENO)
			close(null);
		execlp(compiler, compiler, "--sm", DEVICE_UNKNOWN_SM, (char *)NULL);
		_exit(DEVICE_EXEC_FAILED);
	}
	close(fd[1]);
	while (got < size - 1 && (n = read(fd[0], answer + got, size - 1 - got)) > 0)
		got += (size_t)n;
	close(fd[0]);
	(void)waitpid(pid, &status, 0);
	answer[got] = '\0';
	return (got);
}

/* The list is the compiler's words, not an ordered one: lowest and newest are taken after sorting it. */
static inline void
device_sort_targets(int *known, int n)
{
	for (int i = 1; i < n; i++)
		for (int j = i; j > 0 && known[j - 1] > known[j]; j--) {
			int swap = known[j];

			known[j] = known[j - 1];
			known[j - 1] = swap;
		}
}

/* The targets the compiler knows, sorted ascending: how many (0 when the compiler cannot be asked). */
static inline int
device_compiler_targets(int *known, int max)
{
	const char *compiler = getenv(DEVICE_COMPILER_VARIABLE);
	char answer[DEVICE_LIST_BYTES];
	const char *p;
	int n = 0;

	(void)device_compiler_answer(compiler != NULL && compiler[0] != '\0' ? compiler : DEVICE_COMPILER_DEFAULT, answer, sizeof(answer));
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
	device_sort_targets(known, n);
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
	struct device_target *t = device_target_state();

	if (min_sm > t->required)
		t->required = min_sm;
	if (sm != 0 && sm < min_sm) {
		printf("SKIPPED %s: it needs sm_%d (%s); the target of this card is sm_%d\n", what, min_sm, why, sm);
		fflush(stdout);
		exit(DEVICE_SKIPPED);
	}
}

/*
 * The text of ptx with its .target line set to the target of the card.  Writes into out (size bytes); returns out, or NULL when the
 * text does not fit.  With DEVICE_PTX_DUMP=FILE it writes the text to FILE and exits 0.
 *
 * The target of a text goes down only when the program says it needs less: the lowest target the exercise runs on is what device_requires
 * stated, and without one it is the target the text names.  A card below that minimum skips the exercise by name (DEVICE_SKIPPED), it
 * never relabels the text.  The suffix a (and f) is kept only when the card is of the text's generation and not below the target the
 * text names: the arch-specific forms of sm_121a are not those of sm_120a.
 */
static inline int
device_text_target(const char *digits, const char **after)
{
	int value = atoi(digits);

	while (*digits >= '0' && *digits <= '9')
		digits++;
	*after = digits;
	return (value);
}

/* A card below the minimum of the text does not run it: skipped by name, never relabelled. */
static inline void
device_skip_below_minimum(const char *digits, const char *end, int text_sm, int sm)
{
	int required = device_target_state()->required;

	if (sm >= (required != 0 ? required : text_sm))
		return;
	printf("SKIPPED: the text is for sm_%.*s and no lower target is stated for it; the target of this card is sm_%d\n",
	    (int)(end - digits) + (*end == 'a' || *end == 'f'), digits, sm);
	fflush(stdout);
	exit(DEVICE_SKIPPED);
}

/* The suffix of the text that the card keeps: the card is of the generation of the text and not below the target it names. */
static inline const char *
device_kept_suffix(const char *end, int text_sm, int sm)
{
	static const char *const suffixes[] = { "", "a", "f" };

	if (*end != 'a' && *end != 'f')
		return (suffixes[0]);
	if (sm / DEVICE_CC_MAJOR_UNIT != text_sm / DEVICE_CC_MAJOR_UNIT || sm < text_sm)
		return (suffixes[0]);
	return (suffixes[*end == 'a' ? 1 : 2]);
}

/* With DEVICE_PTX_DUMP=FILE the text is written to FILE and the program ends (status 1 when the file cannot be written). */
static inline void
device_dump_if_asked(const char *text)
{
	const char *name = getenv("DEVICE_PTX_DUMP");
	FILE *file;

	if (name == NULL || name[0] == '\0')
		return;
	file = fopen(name, "w");
	if (file == NULL || fputs(text, file) == EOF || fclose(file) != 0)
		exit(1);
	exit(0);
}

static inline const char *
device_ptx_text(const char *ptx, char *out, size_t size)
{
	static const char mark[] = ".target sm_";
	const char *line = strstr(ptx, mark);
	const char *digits, *end;
	int sm = device_target_sm(), text_sm, n;

	if (line == NULL || sm == 0) {
		n = snprintf(out, size, "%s", ptx);
	} else {
		digits = line + sizeof(mark) - 1;
		text_sm = device_text_target(digits, &end);
		device_skip_below_minimum(digits, end, text_sm, sm);
		n = snprintf(out, size, "%.*s.target sm_%d%s%s", (int)(line - ptx), ptx, sm, device_kept_suffix(end, text_sm, sm),
		    *end == 'a' || *end == 'f' ? end + 1 : end);
	}
	if (n < 0 || (size_t)n >= size)
		return (NULL);
	device_dump_if_asked(out);
	return (out);
}

#endif
