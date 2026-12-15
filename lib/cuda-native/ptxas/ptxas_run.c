/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_run.c - one assembly: run the helper on the PTX, check its answer,
 * write the cubin through a temporary file that is renamed into place, and
 * report.  A helper that refuses the PTX fails the build, naming the
 * helper's own words, unless --ptx-only-on-refusal asks for a cubin that
 * holds the PTX alone (the runtime then compiles it at load and reports
 * the kernel there).
 */
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ptxas.h"

#define TEMP_SUFFIX "/.nvptxas.XXXXXXXX"

/* The directory part of a path ("." for none). */
static char *
parent_of(const char *path)
{
	const char *slash = strrchr(path, '/');
	size_t n;
	char *dir;

	if (slash == NULL)
		return strdup(".");
	n = slash == path ? 1 : (size_t)(slash - path);
	dir = malloc(n + 1);
	if (dir == NULL)
		return NULL;
	memcpy(dir, path, n);
	dir[n] = '\0';
	return dir;
}

/* Write the bytes to the output through a temporary file in its directory
 * and rename it into place.  Time: O(bytes).  Space: O(path). */
static void
write_output(const char *output, const uint8_t *data, size_t size)
{
	struct stat st;
	char *dir = parent_of(output), *temp;
	size_t done = 0;
	int fd;

	if (dir == NULL)
		ptxas_fail(PTXAS_EXIT_FAILED, "host memory exhausted");
	if (stat(output, &st) == 0 && S_ISDIR(st.st_mode))
		ptxas_fail(PTXAS_EXIT_FAILED, "output is a directory: %s",
		    output);
	if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
		ptxas_fail(PTXAS_EXIT_FAILED, "output directory does not "
		    "exist: %s", dir);
	temp = malloc(strlen(dir) + sizeof(TEMP_SUFFIX));
	if (temp == NULL)
		ptxas_fail(PTXAS_EXIT_FAILED, "host memory exhausted");
	snprintf(temp, strlen(dir) + sizeof(TEMP_SUFFIX), "%s" TEMP_SUFFIX,
	    dir);
	fd = mkstemp(temp);
	if (fd < 0)
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot write output: %s: %s",
		    output, strerror(errno));
	while (done < size) {
		ssize_t n = write(fd, data + done, size - done);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			close(fd);
			unlink(temp);
			ptxas_fail(PTXAS_EXIT_FAILED, "cannot write output: "
			    "%s", output);
		}
		done += (size_t)n;
	}
	(void)fchmod(fd, 0644);
	if (close(fd) != 0 || rename(temp, output) != 0) {
		unlink(temp);
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot write output: %s",
		    output);
	}
	free(temp);
	free(dir);
}

/* The helper's options this run needs, checked before the helper compiles. */
static void
helper_features(const struct ptxas_options *options, int *pass_opt,
    int *pass_maxreg)
{
	struct ptxas_helper_caps caps;
	char complaint[PTXAS_COMPLAINT_MAX];

	*pass_opt = 0;
	*pass_maxreg = 0;
	if (!options->opt_given && options->maxrregcount == 0)
		return;
	if (ptxas_helper_probe(&caps, complaint, sizeof(complaint)) != 0)
		ptxas_fail(PTXAS_EXIT_FAILED, "%s", complaint);
	*pass_opt = options->opt_given && caps.opt;
	if (options->maxrregcount != 0 && !caps.maxreg)
		ptxas_fail(PTXAS_EXIT_REFUSED, "-maxrregcount is not "
		    "supported: the PTX compiler %s has no %s option; "
		    "build without -maxrregcount or install a newer "
		    "compiler", ptxas_helper_path(), PTXAS_HELPER_MAXREG_FLAG);
	*pass_maxreg = options->maxrregcount != 0;
}

/* The cubin of one run: the answer (or none) and the PTX. */
static void
emit_cubin(const struct ptxas_options *options,
    const struct ptxas_input *input, const uint8_t *answer, size_t answer_size)
{
	struct cncubin_info info;
	uint8_t *cubin = NULL;
	size_t size = 0;
	enum cncubin_error err;

	memset(&info, 0, sizeof(info));
	snprintf(info.arch, sizeof(info.arch), "%s", options->gpu_name);
	snprintf(info.compiler, sizeof(info.compiler), "%s",
	    PTXAS_COMPILER_NAME);
	info.ptx_major = input->ptx_major;
	info.ptx_minor = input->ptx_minor;
	info.opt_level = options->opt_level;
	info.debug = options->debug;
	info.lineinfo = options->lineinfo;
	err = cncubin_write(&info, answer, answer_size,
	    (const uint8_t *)input->text, input->size, &cubin, &size);
	if (err != CNCUBIN_OK)
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot make the cubin: %s",
		    cncubin_strerror(err));
	write_output(options->output, cubin, size);
	free(cubin);
}

/* Check the answer, print the resource lines of -v and say how many
 * kernels and bytes of code it holds. */
static void
check_answer(const struct ptxas_options *options,
    const struct ptxas_helper_result *result, size_t *kernels,
    size_t *kernel_code_bytes)
{
	struct cncubin_entry *entries = NULL;
	size_t count = 0, i;
	enum cncubin_error err;

	err = cncubin_answer_entries(result->answer, result->answer_size,
	    &entries, &count);
	if (err != CNCUBIN_OK)
		ptxas_fail(PTXAS_EXIT_FAILED, "the PTX compiler %s gave an "
		    "answer that does not fit its contract (%s); it may be "
		    "another version", result->path, cncubin_strerror(err));
	*kernel_code_bytes = 0;
	for (i = 0; i < count; i++)
		*kernel_code_bytes += entries[i].code_bytes;
	*kernels = count;
	if (options->verbose)
		ptxas_print_resources(options, entries, count);
	free(entries);
}

/* Time: O(PTX + answer).  Space: O(PTX + answer). */
void
ptxas_assemble(const struct ptxas_options *options)
{
	struct ptxas_input input;
	struct ptxas_helper_result result;
	unsigned sm;
	char suffix;
	int pass_opt, pass_maxreg;

	ptxas_read_input(options, &input);
	if (!input.has_entry) {
		/* The helper refuses a module with no kernel, and a build
		 * system identifies the compiler with such a module.  The
		 * cubin holds the PTX alone and no code. */
		emit_cubin(options, &input, NULL, 0);
		if (options->verbose)
			fprintf(stderr, "ptxas info    : no .entry in %s: the "
			    "cubin holds the PTX and no code; if the PTX should "
			    "have a kernel, check that its .entry is not in a "
			    "comment or a string\n", options->input);
		ptxas_trace(options, 0, 0, 1);
		free(input.text);
		return;
	}
	(void)cncubin_parse_arch(options->gpu_name, &sm, &suffix);
	helper_features(options, &pass_opt, &pass_maxreg);
	ptxas_helper_run(&input, sm, options, pass_opt, pass_maxreg, &result);
	if (result.status == PTXAS_HELPER_OK) {
		size_t kernels, kernel_code_bytes;

		check_answer(options, &result, &kernels, &kernel_code_bytes);
		emit_cubin(options, &input, result.answer, result.answer_size);
		ptxas_trace(options, kernels, kernel_code_bytes, 0);
	} else if (result.status == PTXAS_HELPER_REFUSED &&
	    options->ptx_only_on_refusal) {
		fprintf(stderr, "%s: warning: the PTX compiler refused %s: %s; "
		    "writing a PTX-only cubin, which the runtime compiles at "
		    "load\n", ptxas_name, options->input, result.complaint);
		emit_cubin(options, &input, NULL, 0);
		ptxas_trace(options, 0, 0, 1);
	} else {
		ptxas_fail(PTXAS_EXIT_FAILED, "%s: %s", options->input,
		    result.complaint);
	}
	free(result.answer);
	free(input.text);
}
