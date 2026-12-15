/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublas-conf - the conformance checker of a cuBLAS subset.  It loads the
 * library by name, runs every entry point the subset names against fixed
 * vectors and a CPU reference, and prints the table, a JSON document or
 * JSON lines.  Exit: 0 every case passed, 1 a case failed or an entry point
 * is missing, 2 the usage is wrong or the library cannot be loaded.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conf.h"

#define EXIT_FAIL 1
#define EXIT_USAGE 2
#define DEFAULT_LIBRARY "libcublas.so.13"
#define DEFAULT_MEMORY "host"

/* The names of the entry points, in the order of enum conf_entry_id; the
 * entry points from E_STRSM on are the ones the library refuses. */
static const char *const names[E_COUNT] = {
	"cublasCreate_v2", "cublasDestroy_v2", "cublasGetVersion_v2",
	"cublasSetStream_v2", "cublasSetMathMode", "cublasSetWorkspace_v2",
	"cublasGetStatusString", "cublasSgemm_v2", "cublasSgemmBatched",
	"cublasSgemmStridedBatched", "cublasGemmEx", "cublasGemmBatchedEx",
	"cublasGemmStridedBatchedEx", "cublasLtCreate", "cublasLtDestroy",
	"cublasLtMatmulDescCreate", "cublasLtMatmulDescDestroy",
	"cublasLtMatmulDescSetAttribute", "cublasLtMatrixLayoutCreate",
	"cublasLtMatrixLayoutDestroy", "cublasLtMatrixLayoutSetAttribute",
	"cublasLtMatmulPreferenceCreate", "cublasLtMatmulPreferenceDestroy",
	"cublasStrsmBatched", "cublasLtMatmulAlgoGetHeuristic", "cublasLtMatmul"
};

static int
is_refused(int id)
{
	return (id >= E_STRSM);
}

/* ---- the memory models ---------------------------------------------- */

static void *
host_alloc(size_t bytes)
{
	void *p = calloc(1, bytes + 1);

	if (p == NULL)
		abort();
	return (p);
}
static void host_put(void *d, const void *s, size_t n) { memcpy(d, s, n); }
static void host_get(void *d, const void *s, size_t n) { memcpy(d, s, n); }
static void host_release(void *p) { free(p); }
static void host_sync(void) { }

/* Device memory goes through the runtime the library under test uses. */
static void *rt;
#define RT_HOST_TO_DEVICE 1
#define RT_DEVICE_TO_HOST 2

static void *
dev_alloc(size_t bytes)
{
	void *p = NULL;

	if (((int (*)(void **, size_t))dlsym(rt, "cudaMalloc"))(&p,
	    bytes + 1) != 0)
		abort();
	return (p);
}
static void
dev_put(void *d, const void *s, size_t n)
{
	if (n > 0 && ((int (*)(void *, const void *, size_t, int))dlsym(rt,
	    "cudaMemcpy"))(d, s, n, RT_HOST_TO_DEVICE) != 0)
		abort();
}
static void
dev_get(void *d, const void *s, size_t n)
{
	if (n > 0 && ((int (*)(void *, const void *, size_t, int))dlsym(rt,
	    "cudaMemcpy"))(d, s, n, RT_DEVICE_TO_HOST) != 0)
		abort();
}
static void dev_release(void *p) { ((int (*)(void *))dlsym(rt, "cudaFree"))(p); }
static void dev_sync(void) { ((int (*)(void))dlsym(rt, "cudaDeviceSynchronize"))(); }

int
conf_mem_select(conf_mem *mem, const char *name)
{
	if (strcmp(name, "host") == 0) {
		*mem = (conf_mem){ "host", host_alloc, host_put, host_get,
		    host_release, host_sync };
		return (0);
	}
	if (strcmp(name, "device") != 0)
		return (-1);
	rt = dlopen("libcudart.so.13", RTLD_NOW | RTLD_GLOBAL);
	if (rt == NULL)
		return (-1);
	*mem = (conf_mem){ "device", dev_alloc, dev_put, dev_get, dev_release,
	    dev_sync };
	return (0);
}

/* ---- the run --------------------------------------------------------- */

static int
selected(const conf_ctx *ctx, int id)
{
	return (ctx->only < 0 || ctx->only == id);
}

/* A group of entry points that one runner checks together, and the range
 * of entry points the runner calls (a group may call more than it checks). */
typedef struct group {
	int first, last;
	int needs_first, needs_last;
	void (*run)(conf_ctx *ctx);
} group;
static const group groups[] = {
	{ E_CREATE, E_SETWORKSPACE, E_CREATE, E_SETWORKSPACE, conf_run_handle },
	{ E_STATUSSTRING, E_STATUSSTRING, E_STATUSSTRING, E_STATUSSTRING,
	    conf_run_status_string },
	{ E_LT_CREATE, E_LT_PREF_DESTROY, E_LT_CREATE, E_LT_PREF_DESTROY,
	    conf_run_lt },
	{ E_STRSM, E_LT_MATMUL, E_LT_CREATE, E_LT_MATMUL, conf_run_refused }
};

/* Whether the group has an entry point to run and the library exports every
 * entry point the runner calls. */
static int
group_ready(const conf_ctx *ctx, const group *g)
{
	int i, wanted = 0;

	for (i = g->needs_first; i <= g->needs_last; i++)
		if (ctx->fn[i] == NULL)
			return (0);
	for (i = g->first; i <= g->last; i++)
		wanted |= selected(ctx, i);
	return (wanted);
}

static void
run_gemm(conf_ctx *ctx)
{
	int i;

	for (i = E_SGEMM; i <= E_GEMMSTRIDEDEX; i++) {
		if (!selected(ctx, i) || ctx->fn[i] == NULL ||
		    ctx->handle == NULL)
			continue;
		conf_run_gemm_positive(ctx, i);
		conf_run_gemm_negative(ctx, i);
	}
}

/* The first entry point a group needs and the library lacks, or -1. */
static int
first_missing(const conf_ctx *ctx, int entry)
{
	size_t g;
	int i;

	for (g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
		if (entry < groups[g].first || entry > groups[g].last)
			continue;
		for (i = groups[g].needs_first; i <= groups[g].needs_last; i++)
			if (ctx->fn[i] == NULL)
				return (i);
	}
	return (-1);
}

/* An entry point that was asked for and never ran is a failure, with the
 * reason the run can give: a green table for a library nothing was run
 * against is worse than a red one. */
static void
flag_unrun(conf_ctx *ctx)
{
	int i, missing;

	for (i = 0; i < E_COUNT; i++) {
		conf_entry *e = &ctx->entry[i];

		if (!selected(ctx, i) || e->cases != 0)
			continue;
		e->cases = 1;
		missing = !e->present ? i : first_missing(ctx, i);
		if (missing == i)
			snprintf(e->first, CONF_FIRST_LEN, "not run: the library "
			    "does not export %s", names[i]);
		else if (missing >= 0)
			snprintf(e->first, CONF_FIRST_LEN, "not run: the library "
			    "does not export %s, which the checks of %s call",
			    names[missing], names[i]);
		else
			snprintf(e->first, CONF_FIRST_LEN, "not run: %s",
			    ctx->handle == NULL ? "cublasCreate_v2 gave no handle" :
			    "no case was made for it (a checker fault: report it "
			    "with the output of --list)");
	}
}

static void
run_all(conf_ctx *ctx)
{
	size_t g;

	if (ctx->fn[E_CREATE] != NULL)
		((cublasStatus_t (*)(cublasHandle_t *))ctx->fn[E_CREATE])(
		    &ctx->handle);
	for (g = 0; g < sizeof(groups) / sizeof(groups[0]); g++)
		if (group_ready(ctx, &groups[g]))
			groups[g].run(ctx);
	run_gemm(ctx);
	if (ctx->handle != NULL && ctx->fn[E_DESTROY] != NULL)
		((cublasStatus_t (*)(cublasHandle_t))ctx->fn[E_DESTROY])(
		    ctx->handle);
	flag_unrun(ctx);
}

static void
usage(FILE *out)
{
	fprintf(out,
	    "usage: cublas-conf [--lib PATH] [--memory host|device] [--large]\n"
	    "                   [--entry NAME] [--json | --jsonl | --list]\n"
	    "       cublas-conf --version | --help\n"
	    "  --lib PATH      the library to check (default %s; a name without\n"
	    "                  a slash is searched by the dynamic linker only)\n"
	    "  --memory M      host (default) or device, through libcudart.so.13\n"
	    "  --large         also run the large sizes\n"
	    "  --entry NAME    run one entry point (see --list)\n"
	    "  --json          write one JSON document, schema cublas-conf/1\n"
	    "  --jsonl         write JSON lines: a header, an entry each, a total\n"
	    "  --list          name the entry points and whether each is refused\n"
	    "  --version       print the version of the checker\n"
	    "exit: 0 every case passed, 1 a case failed, an entry point is missing\n"
	    "or nothing ran, 2 usage error or the library cannot be loaded\n",
	    DEFAULT_LIBRARY);
}

static int
find_entry(const char *name)
{
	int i;

	for (i = 0; i < E_COUNT; i++)
		if (strcmp(names[i], name) == 0)
			return (i);
	return (-1);
}

/* The options of the command line. */
typedef struct options {
	const char *memory;
	int json, jsonl, list;
} options;

/* An option that takes a value. */
static int
is_valued(const char *name)
{
	return (strcmp(name, "--lib") == 0 || strcmp(name, "--memory") == 0 ||
	    strcmp(name, "--entry") == 0);
}

static int
parse_valued(conf_ctx *ctx, options *o, const char *name, const char *value)
{
	if (strcmp(name, "--lib") == 0) {
		ctx->lib_path = value;
	} else if (strcmp(name, "--memory") == 0) {
		o->memory = value;
	} else {
		ctx->only = find_entry(value);
		if (ctx->only < 0) {
			fprintf(stderr, "cublas-conf: no entry point %s; see --list\n",
			    value);
			return (-1);
		}
	}
	return (0);
}

/* The flags; 1 when the argument is one. */
static int
parse_flag(conf_ctx *ctx, options *o, const char *a)
{
	if (strcmp(a, "--json") == 0)
		o->json = 1;
	else if (strcmp(a, "--jsonl") == 0)
		o->jsonl = 1;
	else if (strcmp(a, "--list") == 0)
		o->list = 1;
	else if (strcmp(a, "--large") == 0)
		ctx->large = 1;
	else
		return (0);
	return (1);
}

/* 0 go on, 1 done with exit 0, -1 usage error. */
static int
parse_args(conf_ctx *ctx, options *o, int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
			usage(stdout);
			return (1);
		}
		if (strcmp(a, "--version") == 0) {
			printf("cublas-conf %s\n", CONF_VERSION_STRING);
			return (1);
		}
		if (parse_flag(ctx, o, a))
			continue;
		if (!is_valued(a)) {
			fprintf(stderr, "cublas-conf: unknown option %s\n", a);
			usage(stderr);
			return (-1);
		}
		if (i + 1 >= argc) {
			fprintf(stderr, "cublas-conf: %s needs a value\n", a);
			usage(stderr);
			return (-1);
		}
		if (parse_valued(ctx, o, a, argv[i + 1]) != 0) {
			usage(stderr);
			return (-1);
		}
		i++;
	}
	if (o->json + o->jsonl + o->list > 1) {
		fprintf(stderr, "cublas-conf: --json, --jsonl and --list "
		    "cannot be combined\n");
		usage(stderr);
		return (-1);
	}
	return (0);
}

static void
print_list(void)
{
	int i;

	for (i = 0; i < E_COUNT; i++)
		printf("%s\t%s\n", names[i], is_refused(i) ? "refused" :
		    "implemented");
}

/* Load the library and look up every entry point. */
static int
load_library(conf_ctx *ctx)
{
	int i;

	ctx->lib = dlopen(ctx->lib_path, RTLD_NOW | RTLD_LOCAL);
	if (ctx->lib == NULL) {
		fprintf(stderr, "cublas-conf: cannot load %s: %s\n", ctx->lib_path,
		    dlerror());
		if (strchr(ctx->lib_path, '/') == NULL)
			fprintf(stderr, "cublas-conf: a name without a slash is "
			    "searched by the dynamic linker only: give a path such "
			    "as ./%s, or set LD_LIBRARY_PATH\n", ctx->lib_path);
		return (-1);
	}
	for (i = 0; i < E_COUNT; i++) {
		ctx->fn[i] = dlsym(ctx->lib, names[i]);
		ctx->entry[i].present = ctx->fn[i] != NULL;
	}
	return (0);
}

int
main(int argc, char **argv)
{
	static conf_ctx ctx;
	options o = { DEFAULT_MEMORY, 0, 0, 0 };
	unsigned cases = 0, passed = 0;
	int i, rc;

	ctx.lib_path = DEFAULT_LIBRARY;
	ctx.only = -1;
	rc = parse_args(&ctx, &o, argc, argv);
	if (rc != 0)
		return (rc < 0 ? EXIT_USAGE : 0);
	for (i = 0; i < E_COUNT; i++) {
		ctx.entry[i].name = names[i];
		ctx.entry[i].refused = is_refused(i);
	}
	if (o.list) {
		print_list();
		return (0);
	}
	if (conf_mem_select(&ctx.mem, o.memory) != 0) {
		if (strcmp(o.memory, "device") == 0)
			fprintf(stderr, "cublas-conf: cannot load "
			    "libcudart.so.13 for --memory device: %s\n", dlerror());
		else
			fprintf(stderr, "cublas-conf: unknown memory \"%s\"; use "
			    "host or device\n", o.memory);
		return (EXIT_USAGE);
	}
	if (load_library(&ctx) != 0)
		return (EXIT_USAGE);
	run_all(&ctx);
	conf_totals(&ctx, &cases, &passed);
	if (o.json || o.jsonl)
		conf_print_json(&ctx, o.jsonl);
	else
		conf_print_table(&ctx);
	return (cases != passed || cases == 0 ? EXIT_FAIL : 0);
}
