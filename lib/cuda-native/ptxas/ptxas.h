/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas.h - the cuda-native ptxas: it assembles PTX into a cuda-native
 * cubin by running the PTX compiler helper nvptx-compile.  See nvptxas(1).
 *
 * The files are split by concern: ptxas_options.c reads the command line,
 * ptxas_input.c reads and checks the PTX, ptxas_helper.c finds and runs the
 * helper, ptxas_run.c turns the helper's answer into the cubin file,
 * ptxas_report.c prints the usage, the version, the resource lines of -v and
 * the trace, ptxas_main.c ties them together.
 */
#ifndef PTXAS_H
#define PTXAS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "cncubin.h"

/* Exit statuses: a refusal of the command line is 2, a failed step is 1. */
#define PTXAS_EXIT_FAILED 1
#define PTXAS_EXIT_REFUSED 2

/* The CUDA release the SDK answers to, and our own release; mksdk.sh fills
 * the placeholders from cuda.h. */
#define PTXAS_CUDA_MAJOR @CUDA_API_MAJOR@
#define PTXAS_CUDA_MINOR @CUDA_API_MINOR@
#define PTXAS_VERSION_TEXT "@CUDA_NATIVE_VERSION@"
#define PTXAS_VERSION_MAJOR @CUDA_NATIVE_VERSION_MAJOR@
#define PTXAS_VERSION_MINOR @CUDA_NATIVE_VERSION_MINOR@
#define PTXAS_VERSION_PATCH @CUDA_NATIVE_VERSION_PATCH@
/* The patch number is also the build number of the compilation tools. */
#define PTXAS_CUDA_BUILD PTXAS_VERSION_PATCH

/* The helper: where it is, how long it may run, what it is called. */
#define PTXAS_HELPER_DEFAULT "/usr/local/libexec/cuda-native/nvptx-compile"
#define PTXAS_HELPER_ENV "CUDA_NATIVE_PTX_COMPILER"
#define PTXAS_TIMEOUT_ENV "CUDA_NATIVE_PTX_TIMEOUT_MS"
#define PTXAS_TIMEOUT_DEFAULT_MS 120000L
#define PTXAS_TIMEOUT_CEILING_MS 3600000L
/* The options the helper may have; its --help text names the ones it has. */
#define PTXAS_HELPER_OPT_FLAG "--opt"
#define PTXAS_HELPER_MAXREG_FLAG "--maxrregcount"
/* The largest answer read from the helper, and of a complaint kept. */
#define PTXAS_ANSWER_MAX CNCUBIN_CODE_MAX
#define PTXAS_COMPLAINT_MAX 4096
/* The file written when -o is not given. */
#define PTXAS_DEFAULT_OUTPUT "elf.o"
/* The highest value -maxrregcount takes: a thread has 255 registers. */
#define PTXAS_MAXREG_MAX ((unsigned long)CNCUBIN_GPRS_MAX)
/* The optimisation level when no -O option is given. */
#define PTXAS_OPT_LEVEL_DEFAULT 3u
/* The name of the helper recorded in the header of a cubin. */
#define PTXAS_COMPILER_NAME "nvptx-compile"

/* What the command line asked for. */
struct ptxas_options {
	const char *gpu_name;
	const char *output;
	const char *input;
	unsigned opt_level;
	int opt_given;
	int debug;
	int lineinfo;
	int verbose;
	int ptx_only_on_refusal;
	unsigned long maxrregcount;	/* 0 when not given */
	int version;
	int version_json;
	int help;
};

/* The name the user typed, for the diagnostics.  It is the program_name of
 * nvfatbin_args.c, whose argument checks ptxas shares. */
#define ptxas_name program_name
extern const char *program_name;

/* The PTX read and checked. */
struct ptxas_input {
	char *text;
	size_t size;
	unsigned ptx_major;
	unsigned ptx_minor;
	int has_entry;		/* a .entry directive outside the comments */
};

/* Say what went wrong and stop with the status given. */
void ptxas_fail(int status, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3), noreturn))
#endif
    ;

/* ptxas_options.c: read the command line; a refusal stops the program. */
void ptxas_parse(int argc, char **argv, struct ptxas_options *options);

/* ptxas_input.c: read the PTX and check it against --gpu-name; a failure
 * stops the program with the status 1. */
void ptxas_read_input(const struct ptxas_options *options,
    struct ptxas_input *input);

/* The result of running the helper. */
enum ptxas_helper_status {
	PTXAS_HELPER_OK,	/* the answer is in answer/answer_size */
	PTXAS_HELPER_REFUSED,	/* it exited with a failure: its text is in complaint */
	PTXAS_HELPER_FAILED	/* it could not be run, or timed out; text in complaint */
};

struct ptxas_helper_result {
	enum ptxas_helper_status status;
	uint8_t *answer;
	size_t answer_size;
	char complaint[PTXAS_COMPLAINT_MAX];
	char path[1024];
};

/* ptxas_helper.c: the path of the helper as libcuda finds it. */
const char *ptxas_helper_path(void);
/* What the helper says it can do: the options its --help text names, each
 * as a whole word. */
struct ptxas_helper_caps {
	int opt;
	int maxreg;
};
/* Ask the helper once.  0, or -1 with the reason in complaint when it cannot
 * be run (missing, not executable, too slow); a helper that has no --help
 * has no optional option. */
int ptxas_helper_probe(struct ptxas_helper_caps *caps, char *complaint,
    size_t size);
/* Run the helper for one module.  sm is the architecture number; opt and
 * maxreg are passed only when non-negative / non-zero and the caller has
 * checked that the helper has them. */
void ptxas_helper_run(const struct ptxas_input *input, unsigned sm,
    const struct ptxas_options *options, int pass_opt, int pass_maxreg,
    struct ptxas_helper_result *result);

/* ptxas_run.c: assemble one input into one output file. */
void ptxas_assemble(const struct ptxas_options *options);

/* ptxas_report.c */
void ptxas_usage(FILE *stream);
void ptxas_print_version(int json);
void ptxas_print_resources(const struct ptxas_options *options,
    const struct cncubin_entry *entries, size_t count);
void ptxas_trace(const struct ptxas_options *options, size_t kernels,
    size_t kernel_code_bytes, int ptx_only);

#endif /* PTXAS_H */
