/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_arch.c - the architecture options: -arch, -gencode and -code, and
 * -arch=native, which asks cuda-native-info for the device.
 *
 * clang builds a cubin per --cuda-gpu-arch and adds PTX for each
 * --cuda-include-ptx, so every code= item becomes one of the two; the
 * arch= half of -gencode (the virtual architecture) has no clang option,
 * because clang compiles the source for each real architecture itself.
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvcc.h"

/* The most output of cuda-native-info that is read. */
#define INFO_OUTPUT_MAX 65536
/* Architectures are numbers of at most this many digits (sm_121 is 121). */
#define ARCH_DIGITS_MAX 4
/* The key of the compute capability in the JSON of cuda-native-info. */
#define CC_MAJOR_KEY "\"compute_capability_major\":"
#define CC_MINOR_KEY "\"compute_capability_minor\":"
/* A compute capability 12.1 is architecture 121. */
#define CC_MAJOR_SCALE 10
#define CC_VALUE_MAX 99
#define SM_PREFIX "sm_"
#define COMPUTE_PREFIX "compute_"
#define GENCODE_ARCH_KEY "arch="
#define GENCODE_CODE_KEY "code="

enum arch_name { ARCH_BAD, ARCH_SM, ARCH_COMPUTE };

/* An architecture is one number: the digits in the low half, and the letter
 * of an architecture-specific or family-specific target (sm_120a, sm_120f) in
 * the high half. */
#define ARCH_SUFFIX_SHIFT 16
#define ARCH_NUMBER_MASK 0xffffu
#define ARCH_SUFFIXES "af"

/* The text of an architecture number: 120, or 120a. */
void
nvcc_arch_text(unsigned id, char *out, size_t size)
{
	unsigned suffix = id >> ARCH_SUFFIX_SHIFT;

	if (suffix == 0)
		snprintf(out, size, "%u", id & ARCH_NUMBER_MASK);
	else
		snprintf(out, size, "%u%c", id & ARCH_NUMBER_MASK, (int)suffix);
}

/* Time: O(digits).  Space: O(1). */
static int
parse_number(const char *s, unsigned *number)
{
	size_t len = strlen(s), i;
	unsigned v = 0, suffix = 0;

	if (len > 1 && strchr(ARCH_SUFFIXES, s[len - 1]) != NULL) {
		suffix = (unsigned char)s[len - 1];
		len--;
	}
	if (len == 0 || len > ARCH_DIGITS_MAX)
		return (0);
	for (i = 0; i < len; i++) {
		if (s[i] < '0' || s[i] > '9')
			return (0);
		v = v * 10 + (unsigned)(s[i] - '0');
	}
	*number = v | (suffix << ARCH_SUFFIX_SHIFT);
	return (1);
}

/*
 * Which kind of name "sm_120" or "compute_120" is, and its number.
 * Time: O(length).  Space: O(1).
 */
static enum arch_name
arch_of(const char *text, unsigned *number)
{
	size_t sm = strlen(SM_PREFIX), cp = strlen(COMPUTE_PREFIX);

	if (strncmp(text, SM_PREFIX, sm) == 0 && parse_number(text + sm, number))
		return (ARCH_SM);
	if (strncmp(text, COMPUTE_PREFIX, cp) == 0 && parse_number(text + cp, number))
		return (ARCH_COMPUTE);
	return (ARCH_BAD);
}

/* Add a number to a list once.  Time: O(list).  Space: O(1). */
static void
add_once(unsigned *list, size_t *count, unsigned number)
{
	size_t i;

	for (i = 0; i < *count; i++)
		if (list[i] == number)
			return;
	if (*count >= NVCC_ARCH_MAX)
		nvcc_fail("more than %d architectures", NVCC_ARCH_MAX);
	list[(*count)++] = number;
}

/*
 * One architecture name into a set.  sm_N is a cubin; compute_N is PTX, and
 * the cubin of the same number too, because clang cannot build PTX for an
 * architecture it does not also compile for.
 * Time: O(list).  Space: O(1).
 */
static void
add_name(struct nvcc_archs *set, const char *name, const char *option)
{
	unsigned n = 0;

	switch (arch_of(name, &n)) {
	case ARCH_SM:
		add_once(set->cubin, &set->ncubin, n);
		break;
	case ARCH_COMPUTE:
		add_once(set->ptx, &set->nptx, n);
		add_once(set->cubin, &set->ncubin, n);
		break;
	default:
		nvcc_fail("unknown architecture '%s' in %s; give sm_NN or compute_NN "
		    "(for example sm_120)", name, option);
	}
}

/*
 * A comma list of names, with optional brackets: "sm_120,compute_120" or
 * "[sm_120,compute_120]".
 * Time: O(length).  Space: O(length).
 */
static void
add_list(struct nvcc_archs *set, const char *list, const char *option)
{
	char *copy = nvcc_strdup(list);
	char *save = NULL, *item, *text = copy;
	size_t len = strlen(copy);

	if (len >= 2 && text[0] == '[' && text[len - 1] == ']') {
		text[len - 1] = '\0';
		text++;
	}
	for (item = strtok_r(text, ",", &save); item != NULL;
	    item = strtok_r(NULL, ",", &save))
		add_name(set, item, option);
	free(copy);
}

/*
 * One piece of a -gencode value: arch=compute_NN or code=list.
 * Time: O(length).  Space: O(length).
 */
static void
gencode_piece(struct nvcc_job *job, const char *piece, int *have_arch, int *have_code)
{
	unsigned n;
	size_t ak = strlen(GENCODE_ARCH_KEY), ck = strlen(GENCODE_CODE_KEY);

	if (strncmp(piece, GENCODE_ARCH_KEY, ak) == 0) {
		if (arch_of(piece + ak, &n) != ARCH_COMPUTE)
			nvcc_fail("-gencode arch= takes compute_NN, not '%s'", piece + ak);
		*have_arch = 1;
	} else if (strncmp(piece, GENCODE_CODE_KEY, ck) == 0) {
		add_list(&job->from_gencode, piece + ck, "-gencode");
		*have_code = 1;
	} else {
		nvcc_fail("-gencode takes arch=compute_NN,code=...; '%s' is neither", piece);
	}
}

/*
 * Split "arch=compute_120,code=[sm_120,compute_120]" at the commas that
 * are outside brackets.
 * Time: O(length).  Space: O(length).
 */
static void
gencode(struct nvcc_job *job, const char *value)
{
	const char *p, *start = value;
	int depth = 0, have_arch = 0, have_code = 0;
	char *piece;

	for (p = value;; p++) {
		if (*p == '[')
			depth++;
		else if (*p == ']')
			depth--;
		if (!((*p == ',' && depth == 0) || *p == '\0'))
			continue;
		piece = nvcc_alloc((size_t)(p - start) + 1);
		memcpy(piece, start, (size_t)(p - start));
		gencode_piece(job, piece, &have_arch, &have_code);
		free(piece);
		if (*p == '\0')
			break;
		start = p + 1;
	}
	if (!have_arch || !have_code)
		nvcc_fail("-gencode needs both arch= and code=, for example "
		    "-gencode arch=compute_120,code=sm_120");
}

void
nvcc_arch_option(struct nvcc_job *job, enum nvcc_action action, const char *value)
{
	switch (action) {
	case NVCC_ACT_ARCH:
		if (strcmp(value, "native") == 0) {
			job->native = 1;
		} else if (strcmp(value, "all") == 0 || strcmp(value, "all-major") == 0) {
			nvcc_fail("-arch=%s names every architecture of another toolkit; "
			    "name the architectures: -arch=sm_120 or -gencode "
			    "arch=compute_120,code=sm_120", value);
		} else {
			add_name(&job->from_arch, value, "-arch");
		}
		break;
	case NVCC_ACT_CODE:
		add_list(&job->from_code, value, "-code");
		break;
	default:
		gencode(job, value);
		break;
	}
}

/*
 * The architectures cuda-native-info reports: the number after each
 * compute_capability_major key and the minor that follows it.  A device with
 * a null capability is skipped.
 * Time: O(output).  Space: O(1).
 */
static void
read_native(struct nvcc_archs *set, const char *json)
{
	const char *p = json, *minor;

	while ((p = strstr(p, CC_MAJOR_KEY)) != NULL) {
		char *end;
		long major, min;

		p += strlen(CC_MAJOR_KEY);
		while (*p == ' ')
			p++;
		major = strtol(p, &end, 10);
		if (end == p || major < 0 || major > CC_VALUE_MAX)
			continue;
		minor = strstr(end, CC_MINOR_KEY);
		if (minor == NULL)
			break;
		minor += strlen(CC_MINOR_KEY);
		while (*minor == ' ')
			minor++;
		min = strtol(minor, &end, 10);
		if (end == minor || min < 0 || min > CC_VALUE_MAX)
			continue;
		add_once(set->cubin, &set->ncubin, (unsigned)(major * CC_MAJOR_SCALE + min));
		p = end;
	}
}

/*
 * -arch=native: ask cuda-native-info for the devices.  The program is
 * CUDA_NATIVE_INFO (not for a setuid or setgid process), else bin/ of the
 * SDK, else the one in PATH.
 * Time: O(run + output).  Space: O(INFO_OUTPUT_MAX).
 */
static void
resolve_native(struct nvcc_archs *set, const char *sdk)
{
	static char out[INFO_OUTPUT_MAX];
	char own[4200];
	const char *env = nvcc_privileged() ? NULL : getenv("CUDA_NATIVE_INFO");
	const char *prog = "cuda-native-info";
	const char *args[3];

	if (env != NULL && *env != '\0') {
		prog = env;
	} else {
		snprintf(own, sizeof(own), "%s/bin/cuda-native-info", sdk);
		if (access(own, X_OK) == 0)
			prog = own;
	}
	args[0] = prog;
	args[1] = "--json";
	args[2] = NULL;
	if (nvcc_capture(args, out, sizeof(out)) != 0)
		nvcc_fail("-arch=native: cannot run %s --json; name the architecture, "
		    "for example -arch=sm_120", prog);
	read_native(set, out);
	if (set->ncubin == 0)
		nvcc_fail("-arch=native: no CUDA device found by cuda-native-info; "
		    "name the architecture, for example -arch=sm_120");
}

/*
 * Choose the architectures: -gencode when given, else -code, else -arch
 * (native resolved now), else the default.
 * Time: O(devices).  Space: O(1).
 */
void
nvcc_arch_finish(struct nvcc_job *job, const char *sdk)
{
	if (job->native && job->from_gencode.ncubin == 0 && job->from_code.ncubin == 0)
		resolve_native(&job->from_arch, sdk);
	if (job->from_gencode.ncubin != 0)
		job->archs = job->from_gencode;
	else if (job->from_code.ncubin != 0)
		job->archs = job->from_code;
	else if (job->from_arch.ncubin != 0)
		job->archs = job->from_arch;
	else
		add_once(job->archs.cubin, &job->archs.ncubin, NVCC_DEFAULT_ARCH);
}
