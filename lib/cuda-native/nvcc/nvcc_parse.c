/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_parse.c - read an nvcc command line into a job, through the option
 * table.  An option the table does not know is refused (or, with
 * -forward-unknown-to-host-compiler, handed to the host compile).
 */

#include <stdlib.h>
#include <string.h>

#include "nvcc.h"

/* The suffixes of the sources of each language. */
static const char *const cuda_suffixes[] = { ".cu", NULL };
static const char *const c_suffixes[] = { ".c", NULL };
static const char *const cxx_suffixes[] = {
	".cc", ".cpp", ".cxx", ".C", ".c++", ".cp", NULL
};

/* Time: O(suffixes).  Space: O(1). */
static int
has_suffix(const char *path, const char *const *suffixes)
{
	size_t len = strlen(path), i;

	for (i = 0; suffixes[i] != NULL; i++) {
		size_t s = strlen(suffixes[i]);

		if (len > s && strcmp(path + len - s, suffixes[i]) == 0)
			return (1);
	}
	return (0);
}

enum nvcc_lang
nvcc_lang_from_path(const char *path)
{
	if (has_suffix(path, cuda_suffixes))
		return (NVCC_LANG_CUDA);
	if (has_suffix(path, c_suffixes))
		return (NVCC_LANG_C);
	if (has_suffix(path, cxx_suffixes))
		return (NVCC_LANG_CXX);
	return (NVCC_LANG_OBJECT);
}

void
nvcc_job_init(struct nvcc_job *job)
{
	memset(job, 0, sizeof(*job));
	job->phase = NVCC_PHASE_LINK;
	job->cudart = NVCC_CUDART_STATIC;
}

/* The language an -x value names. */
static enum nvcc_lang
lang_of_x(const char *value)
{
	if (strcmp(value, "cu") == 0 || strcmp(value, "cuda") == 0)
		return (NVCC_LANG_CUDA);
	if (strcmp(value, "c++") == 0)
		return (NVCC_LANG_CXX);
	if (strcmp(value, "c") == 0)
		return (NVCC_LANG_C);
	if (strcmp(value, "none") == 0)
		return (NVCC_LANG_AUTO);
	nvcc_fail("unsupported input type '%s' for -x; give cu, c++, c or none", value);
}

/* Add an input file with the language of -x or of its suffix. */
static void
add_input(struct nvcc_job *job, const char *path, enum nvcc_lang forced)
{
	if (job->ninputs >= NVCC_INPUT_MAX)
		nvcc_fail("more than %d input files", NVCC_INPUT_MAX);
	job->inputs[job->ninputs].path = path;
	job->inputs[job->ninputs].lang =
	    forced != NVCC_LANG_AUTO ? forced : nvcc_lang_from_path(path);
	job->ninputs++;
}

/* The runtime named by --cudart. */
static enum nvcc_cudart
cudart_of(const char *value)
{
	if (strcmp(value, "static") == 0)
		return (NVCC_CUDART_STATIC);
	if (strcmp(value, "shared") == 0)
		return (NVCC_CUDART_SHARED);
	if (strcmp(value, "none") == 0)
		return (NVCC_CUDART_NONE);
	nvcc_fail("--cudart takes static, shared or none, not '%s'", value);
}

/*
 * The actions that add words to one of the lists of the job.  Returns 1 when
 * the action was one of them.
 * Time: O(value).  Space: O(value).
 */
static int
apply_list(struct nvcc_job *job, const struct nvcc_match *m, const char *arg)
{
	const struct nvcc_option *o = m->opt;
	char *joined;
	size_t room;

	switch (o->action) {
	case NVCC_ACT_CLANG:
		if (o->text == NULL)
			nvcc_strv_add(&job->common, arg);
		else
			nvcc_strv_add_template(&job->common, o->text, m->value);
		return (1);
	case NVCC_ACT_LINK:
		nvcc_strv_add_template(&job->link, o->text, m->value);
		return (1);
	case NVCC_ACT_HOST_LIST:
		nvcc_strv_add_host(&job->host, &job->asks, m->value);
		return (1);
	case NVCC_ACT_FATBIN_LIST:
		nvcc_strv_add_pairs(&job->fatbin, "", m->value);
		nvcc_strv_add_pairs(&job->common, o->text, m->value);
		return (1);
	case NVCC_ACT_PTXAS_LIST:
		nvcc_strv_add_pairs(&job->common, o->text, m->value);
		return (1);
	case NVCC_ACT_LINKER_LIST:
		room = strlen(o->text) + strlen(m->value) + 1;
		joined = nvcc_alloc(room);
		snprintf(joined, room, "%s%s", o->text, m->value);
		nvcc_strv_add(&job->linker, joined);
		free(joined);
		return (1);
	default:
		return (0);
	}
}

/*
 * The actions that set one value of the job.
 * Time: O(value).  Space: O(1).
 */
static void
apply_mode(struct nvcc_job *job, const struct nvcc_match *m, const char *arg)
{
	const struct nvcc_option *o = m->opt;

	switch (o->action) {
	case NVCC_ACT_PHASE:
		if (job->phase_set && (job->phase != o->phase ||
		    strcmp(job->phase_text, o->text) != 0))
			nvcc_fail("%s conflicts with an earlier phase option; give one of "
			    "-E, -M, -MM, -c, -ptx, -cubin, -fatbin, -link", arg);
		job->phase = o->phase;
		job->phase_text = o->text;
		job->phase_set = 1;
		break;
	case NVCC_ACT_OUTPUT:
		if (job->output != NULL)
			nvcc_fail("-o is given twice (%s and %s)", job->output, m->value);
		job->output = m->value;
		break;
	case NVCC_ACT_VERBOSE:
		job->verbose = 1;
		break;
	case NVCC_ACT_VERSION:
		job->version = 1;
		break;
	case NVCC_ACT_JSON:
		job->json = 1;
		break;
	case NVCC_ACT_HELP:
		job->help = 1;
		break;
	case NVCC_ACT_CUDART:
		job->cudart = cudart_of(m->value);
		break;
	case NVCC_ACT_CCBIN:
		nvcc_check_ccbin(m->value);
		break;
	case NVCC_ACT_FORWARD:
		job->forward_unknown = 1;
		break;
	default:
		break;
	}
}

/*
 * Apply one matched option.  The row says what to do; the value, when the
 * row has one, is in the match.
 * Time: O(value).  Space: O(value).
 */
static void
apply(struct nvcc_job *job, const struct nvcc_match *m, const char *arg,
    enum nvcc_lang *forced)
{
	const struct nvcc_option *o = m->opt;

	switch (o->action) {
	case NVCC_ACT_ARCH:
	case NVCC_ACT_GENCODE:
	case NVCC_ACT_CODE:
		nvcc_arch_option(job, o->action, m->value);
		break;
	case NVCC_ACT_LANG:
		*forced = lang_of_x(m->value);
		break;
	case NVCC_ACT_REFUSE:
		nvcc_fail("%s: %s", arg, o->text);
	default:
		if (!apply_list(job, m, arg))
			apply_mode(job, m, arg);
		break;
	}
}

/*
 * Read the command line.  A refusal exits; what is not a refusal is in the
 * job.  Options the table does not know are collected and judged at the
 * end, because -forward-unknown-to-host-compiler may come after them.
 * Time: O(arguments x rows).  Space: O(arguments).
 */
void
nvcc_parse(int argc, char **argv, struct nvcc_job *job)
{
	enum nvcc_lang forced = NVCC_LANG_AUTO;
	struct nvcc_match m;
	size_t i;
	int a;

	for (a = 1; a < argc; a++) {
		const char *arg = argv[a];

		if (arg[0] != '-' || arg[1] == '\0') {
			add_input(job, arg, forced);
			continue;
		}
		if (!nvcc_option_find(argc, argv, a, &m)) {
			nvcc_strv_add(&job->unknown, arg);
			continue;
		}
		apply(job, &m, arg, &forced);
		a += m.used_next;
	}
	for (i = 0; i < job->unknown.n; i++) {
		if (!job->forward_unknown)
			nvcc_fail("unknown option %s; nvcc --help lists the options "
			    "(or give -forward-unknown-to-host-compiler)", job->unknown.v[i]);
		nvcc_strv_add(&job->host, "-Xarch_host");
		nvcc_strv_add(&job->host, job->unknown.v[i]);
	}
}
