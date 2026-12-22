/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc.h - the cuda-native nvcc: a compiler driver that turns an nvcc command
 * line into clang command lines.  See nvcc(1).
 *
 * The files are split by concern: nvcc_options.c holds the option table,
 * nvcc_parse.c and nvcc_arch.c read a command line into a job,
 * nvcc_clang.c finds the SDK and clang and runs one command, nvcc_phases.c
 * plans and runs the steps of each phase, nvcc_verbose.c prints the record
 * the build systems read, nvcc_version.c prints --version.
 */

#ifndef NVCC_H
#define NVCC_H

#include <stddef.h>
#include <stdio.h>

/* The name of the tool, in every diagnostic. */
#define NVCC_TOOL "nvcc"

/* The product name, in --version, its JSON and --help. */
#define NVCC_PRODUCT "BSD Native CUDA compiler"

/* Exit statuses: a refusal is 2, a failed step is 1; a clang's own status
 * is passed on unchanged. */
#define NVCC_EXIT_REFUSED 2
#define NVCC_EXIT_FAILED 1

/* The CUDA release the SDK answers to, as numbers (cuda.h CUDA_VERSION). */
#define NVCC_CUDA_MAJOR @CUDA_API_MAJOR@
#define NVCC_CUDA_MINOR @CUDA_API_MINOR@
/* Our own release, filled in by mksdk.sh from CUDA_NATIVE_VERSION in cuda.h;
 * the patch number is also the build number of the compilation tools. */
#define NVCC_VERSION_TEXT "@CUDA_NATIVE_VERSION@"
#define NVCC_VERSION_MAJOR @CUDA_NATIVE_VERSION_MAJOR@
#define NVCC_VERSION_MINOR @CUDA_NATIVE_VERSION_MINOR@
#define NVCC_VERSION_PATCH @CUDA_NATIVE_VERSION_PATCH@
#define NVCC_CUDA_BUILD NVCC_VERSION_PATCH
/* The fix of version.json "fixes" that makes nvcc pass -Wno-unknown-cuda-version. */
#define NVCC_FIX_UNKNOWN_VERSION "unknown_cuda_version"

/* The architecture compiled for when none is given: the lowest the SDK builds
 * (SDK_ARCHS of mksdk.sh). */
#define NVCC_DEFAULT_ARCH 120
/* The most architectures one command line may name. */
#define NVCC_ARCH_MAX 16
/* The most inputs one command line may name. */
#define NVCC_INPUT_MAX 256

/* The ways an option is handled; every row of the table has one. */
enum nvcc_option_kind {
	NVCC_OPT_PHASE,		/* chooses the phase */
	NVCC_OPT_PASS,		/* goes to clang unchanged */
	NVCC_OPT_MAP,		/* is rewritten into clang options */
	NVCC_OPT_HOST,		/* wraps an option for the host compile */
	NVCC_OPT_PTXAS,		/* forwarded to ptxas */
	NVCC_OPT_FATBIN,	/* forwarded to fatbinary */
	NVCC_OPT_ACCEPT,	/* accepted, no effect */
	NVCC_OPT_REFUSE,	/* refused, with the reason and the way out */
	NVCC_OPT_KIND_COUNT
};

/* How an option takes its value. */
enum nvcc_arity {
	NVCC_ARITY_FLAG,	/* no value */
	NVCC_ARITY_VALUE,	/* "-x v", "-x=v", and "-xv" for a one-letter x */
	NVCC_ARITY_PREFIX	/* the whole argument is the option (-Wall) */
};

/* What the driver does with a row beyond its clang text. */
enum nvcc_action {
	NVCC_ACT_CLANG,		/* append the clang text, %s is the value */
	NVCC_ACT_NONE,		/* nothing */
	NVCC_ACT_PHASE,		/* select the phase of the row */
	NVCC_ACT_ARCH,		/* -arch */
	NVCC_ACT_GENCODE,	/* -gencode */
	NVCC_ACT_CODE,		/* -code */
	NVCC_ACT_LANG,		/* -x */
	NVCC_ACT_OUTPUT,	/* -o */
	NVCC_ACT_LINK,		/* -l, -L, -shared: for the link step */
	NVCC_ACT_VERBOSE,	/* -v */
	NVCC_ACT_VERSION,	/* --version */
	NVCC_ACT_JSON,		/* --json */
	NVCC_ACT_HELP,		/* --help */
	NVCC_ACT_CUDART,	/* --cudart */
	NVCC_ACT_CCBIN,		/* -ccbin */
	NVCC_ACT_FORWARD,	/* -forward-unknown-to-host-compiler */
	NVCC_ACT_HOST_LIST,	/* -Xcompiler: comma list to -Xarch_host */
	NVCC_ACT_PTXAS_LIST,	/* -Xptxas: comma list to -Xcuda-ptxas */
	NVCC_ACT_FATBIN_LIST,	/* -Xfatbin: comma list to -Xcuda-fatbinary */
	NVCC_ACT_LINKER_LIST,	/* -Xlinker: comma list to -Wl, */
	NVCC_ACT_RDC_FALSE,	/* -rdc=false: nothing, the default */
	NVCC_ACT_REFUSE		/* refuse with the text of the row */
};

/* The phases; the default is the whole build. */
enum nvcc_phase {
	NVCC_PHASE_LINK,
	NVCC_PHASE_PREPROCESS,
	NVCC_PHASE_DEPS,
	NVCC_PHASE_COMPILE,
	NVCC_PHASE_PTX,
	NVCC_PHASE_CUBIN,
	NVCC_PHASE_FATBIN
};

/* How the CUDA runtime is linked. */
enum nvcc_cudart { NVCC_CUDART_STATIC, NVCC_CUDART_SHARED, NVCC_CUDART_NONE };

/* The language of one input. */
enum nvcc_lang {
	NVCC_LANG_AUTO,		/* from the extension */
	NVCC_LANG_CUDA,
	NVCC_LANG_CXX,
	NVCC_LANG_C,
	NVCC_LANG_OBJECT	/* object, archive or library: link input */
};

/* One row of the option table. */
struct nvcc_option {
	const char *name;	/* the short spelling, for example "-D" */
	const char *alias;	/* the long spelling or NULL */
	enum nvcc_option_kind kind;
	enum nvcc_arity arity;
	enum nvcc_action action;
	enum nvcc_phase phase;	/* for NVCC_ACT_PHASE */
	const char *text;	/* clang template, or the refusal text */
};

/* A growing list of strings. */
struct nvcc_strv {
	char **v;
	size_t n;
	size_t cap;
};

/* The architectures of a job: cubins and PTX, as numbers (sm_120 is 120). */
struct nvcc_archs {
	unsigned cubin[NVCC_ARCH_MAX];
	size_t ncubin;
	unsigned ptx[NVCC_ARCH_MAX];
	size_t nptx;
};

struct nvcc_input {
	const char *path;
	enum nvcc_lang lang;
};

/* What the command line asked for. */
struct nvcc_job {
	enum nvcc_phase phase;
	const char *phase_text;		/* the clang text of the phase row */
	int phase_set;
	struct nvcc_strv common;	/* clang options for every compile */
	struct nvcc_strv host;		/* -Xcompiler items, -Xarch_host each */
	struct nvcc_strv asks;		/* -Xcompiler questions (--version), as they are */
	struct nvcc_strv linker;	/* -Xlinker lists, as -Wl, options */
	struct nvcc_strv link;		/* -l, -L and -shared, for the link step */
	struct nvcc_strv fatbin;	/* -Xfatbin items, for fatbinary itself */
	struct nvcc_strv unknown;	/* options the table does not know */
	struct nvcc_archs from_arch;	/* what -arch named */
	struct nvcc_archs from_code;	/* what -code named */
	struct nvcc_archs from_gencode;	/* what -gencode named */
	struct nvcc_archs archs;	/* the result */
	int native;			/* -arch=native */
	struct nvcc_input inputs[NVCC_INPUT_MAX];
	size_t ninputs;
	const char *output;
	enum nvcc_cudart cudart;
	int verbose;
	int version;
	int json;
	int help;
	int forward_unknown;
};

/* ---- strings (nvcc_util.c) ---- */
void nvcc_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
void *nvcc_alloc(size_t size);
char *nvcc_strdup(const char *s);
void nvcc_strv_add(struct nvcc_strv *sv, const char *s);
void nvcc_strv_add_all(struct nvcc_strv *to, const struct nvcc_strv *from);
void nvcc_strv_add_template(struct nvcc_strv *sv, const char *tmpl, const char *value);
void nvcc_strv_add_pairs(struct nvcc_strv *sv, const char *prefix, const char *list);
void nvcc_strv_add_host(struct nvcc_strv *host, struct nvcc_strv *asks, const char *list);
void nvcc_strv_free(struct nvcc_strv *sv);
/* The words of a command as one line, quoted for a shell. */
void nvcc_words_print(FILE *out, const struct nvcc_strv *argv);

/* ---- the option table (nvcc_options.c) ---- */
extern const struct nvcc_option nvcc_options[];
extern const size_t nvcc_option_count;
const char *nvcc_kind_name(enum nvcc_option_kind kind);
void nvcc_print_help(FILE *out);

/* One lookup result: the row and the value of the option, if it has one. */
struct nvcc_match {
	const struct nvcc_option *opt;
	const char *value;	/* NULL for a flag; points into argv */
	int used_next;		/* the value was the next argument */
};
/* Find the row for argv[i]; 0 when the table does not know it. */
int nvcc_option_find(int argc, char **argv, int i, struct nvcc_match *m);

/* ---- the command line (nvcc_parse.c, nvcc_arch.c) ---- */
void nvcc_job_init(struct nvcc_job *job);
void nvcc_parse(int argc, char **argv, struct nvcc_job *job);
enum nvcc_lang nvcc_lang_from_path(const char *path);
void nvcc_arch_option(struct nvcc_job *job, enum nvcc_action action, const char *value);
void nvcc_arch_finish(struct nvcc_job *job, const char *sdk);
/* The text of an architecture number from the tables above: 120 or 120a. */
void nvcc_arch_text(unsigned id, char *out, size_t size);

/* ---- the SDK, clang and processes (nvcc_clang.c) ---- */
struct nvcc_env {
	char sdk[4096];		/* the SDK root: realpath($0)/.. */
	char clang[4096];	/* the clang++ the SDK found */
	int clang_major;	/* its major version: the libdevice it needs */
};
void nvcc_env_init(struct nvcc_env *env, const char *argv0);
void nvcc_clang_find(struct nvcc_env *env);
/* The --cuda-path for env's clang: the SDK's view of its major; a major the
 * SDK has no libdevice for is refused by name (exit 1). */
const char *nvcc_cuda_path(const struct nvcc_env *env, char *buf, size_t size);
void nvcc_check_ccbin(const char *program);
/* 1 unless version.json of the SDK records that the fix NAME is not needed. */
int nvcc_sdk_fix_needed(const struct nvcc_env *env, const char *name);
/* Run a program with its output captured; 0 when it ran and exited 0. */
int nvcc_capture(const char *const *argv, char *buf, size_t size);
/* Run one command, echoing it when -v; the status is the program's own. */
int nvcc_step(const struct nvcc_strv *argv, int echo);
int nvcc_privileged(void);

/* ---- phases, record, version ---- */
int nvcc_run_job(const struct nvcc_job *job, const struct nvcc_env *env);
int nvcc_sdk_cccl(const struct nvcc_env *env, char *buf, size_t size);
void nvcc_verbose_record(const struct nvcc_job *job, const struct nvcc_env *env);
void nvcc_verbose_command(const struct nvcc_strv *argv);
void nvcc_print_version(int json);

#endif /* NVCC_H */
