/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test.c - modules and kernel launches of libcuda: the module API on
 * the fake launch backend, the PTX scan, the compiler seam against a helper
 * script, and the nvrm launch backend against a scripted compute interface.
 *
 * The library sources are compiled into this program (CUDA_NATIVE_TESTING),
 * so the tests reach the internal seams: the executor of the fake backend,
 * the scan, the parser of the compiler's answer and the nvrm launch ops.
 *
 * Usage: launch_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.  Each negative case names the error path it drives.
 */
#include <sys/stat.h>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_compute.h"
#include "t.h"
#include "nv_image.h"
#include "fake_vecadd.h"

static const char vecadd_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    "// a comment with .entry fake { in it\n"
    "/* a block comment\n   .entry other */\n"
    ".visible .global .align 4 .b8 counter[16];\n"
    ".global .u32 flag;\n"
    ".extern .global .u32 elsewhere;\n"
    ".func (.param .b32 rv) helper(.param .b32 x) { ret; }\n"
    ".visible .entry vecadd(\n"
    "\t.param .u64 vecadd_param_0,\n"
    "\t.param .u64 vecadd_param_1,\n"
    "\t.param .u64 vecadd_param_2,\n"
    "\t.param .u32 vecadd_param_3\n"
    ")\n"
    ".maxntid 256, 1, 1\n"
    "{\n"
    "\t.reg .b32 %r<5>;\n"
    "\t.shared .align 4 .b8 tile[1024];\n"
    "\t{\n\t\tld.param.u64 %rd1, [vecadd_param_0];\n\t}\n"
    "\tret;\n"
    "}\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n"
    ".visible .entry packed(\n"
    "\t.param .align 16 .b8 pack[24],\n"
    "\t.param .u8 flag,\n"
    "\t.param .u64 .ptr .global .align 8 p\n"
    ")\n{\n\t.shared .b8 more[7];\n\t.shared .align 8 .b64 w[2];\n"
    "\t.extern .shared .align 16 .b8 dyn[];\n\tret;\n}\n";

/* The recording of the fake executor. */
static struct {
	unsigned calls;
	unsigned grid[3], block[3], shared;
	size_t param_bytes;
	unsigned char params[64];
	int run_vecadd;
	CUresult result;
} seen;

static CUresult
executor(const cuda_launch_request *r, void *user)
{
	(void)user;
	seen.calls++;
	memcpy(seen.grid, r->grid, sizeof(seen.grid));
	memcpy(seen.block, r->block, sizeof(seen.block));
	seen.shared = r->shared_bytes;
	seen.param_bytes = r->param_bytes;
	if (r->param_bytes <= sizeof(seen.params) && r->params != NULL)
		memcpy(seen.params, r->params, r->param_bytes);
	if (seen.run_vecadd && strcmp(r->entry->name, "vecadd") == 0) {
		CUresult result = fake_vecadd(r, 0);

		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (seen.result);
}

#define LAUNCH(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)                  \
	cuLaunchKernel(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)

static void
check_scan(void)
{
	cuda_ptx_info info;
	const cuda_ptx_entry *e;

	CHECK_EQ(cuda_ptx_scan(vecadd_ptx, sizeof(vecadd_ptx) - 1, &info), 0);
	CHECK_EQ(info.nentries, 3);
	CHECK_EQ(info.nglobals, 2);	/* counter, flag; the extern is a reference */
	CHECK_STR(info.globals[0].name, "counter");
	CHECK_EQ(info.globals[0].size, 16);
	CHECK_EQ(info.globals[1].size, 4);
	e = &info.entries[0];
	CHECK_STR(e->name, "vecadd");
	CHECK_EQ(e->nparams, 4);
	CHECK_EQ(e->params[0].offset, 0);
	CHECK_EQ(e->params[1].offset, 8);
	CHECK_EQ(e->params[2].offset, 16);
	CHECK_EQ(e->params[3].offset, 24);
	CHECK_EQ(e->params[3].size, 4);
	CHECK_EQ(e->param_bytes, 28);
	CHECK_EQ(e->max_threads, 256);
	CHECK_EQ(e->static_shared, 1024);
	CHECK_EQ(info.entries[1].nparams, 0);
	CHECK_EQ(info.entries[1].param_bytes, 0);
	e = &info.entries[2];
	CHECK_EQ(e->nparams, 3);
	CHECK_EQ(e->params[0].offset, 0);
	CHECK_EQ(e->params[0].size, 24);
	CHECK_EQ(e->params[0].align, 16);
	CHECK_EQ(e->params[1].offset, 24);
	CHECK_EQ(e->params[1].size, 1);
	CHECK_EQ(e->params[2].offset, 32);
	CHECK_EQ(e->param_bytes, 40);
	/* 7 bytes, then a 16-byte array of 8-aligned words at offset 8: 24 */
	CHECK_EQ(e->static_shared, 24);
	cuda_ptx_free(&info);
}

/* Each text is refused by the scan with the message part named. */
static void
check_scan_refusals(void)
{
	static const struct {
		const char *text;
		const char *want;
	} bad[] = {
		{ "", "no .version" },
		{ ".version 8.0\n", "no .target" },
		{ ".target sm_120\n", "no .version" },
		{ ".version 8.0\n.target sm_120\n.address_size 32\n",
		    "only 64-bit" },
		{ ".version 8.0\n.target sm_120\n.address_size 48\n",
		    "address size" },
		{ ".version 8.0\n.target sm_120\n.entry k() {\n", "not closed" },
		{ ".version 8.0\n.target sm_120\n.entry k();\n", "no body" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .zz p) {}\n",
		    "type is expected" },
		{ ".version 8.0\n.target sm_120\n.entry k(.reg .u32 p) {}\n",
		    ".param is expected" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .u32 p {}\n",
		    "expected after the parameter" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .align 3 .u32 p) {}\n",
		    "power of two" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .b8 p[]) {}\n",
		    "no size" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .u32 p) {}\n"
		  ".entry k() {}\n", "twice" },
		{ ".version 8.0\n.target sm_120\n.global .u32 g\n",
		    "';' is expected" },
		{ ".version 8.0\n.target sm_120\nbogus\n", "module scope" },
		{ ".version 8.0\n.target sm_120\n/* open\n", "comment" },
		{ ".version 8.0\n.target sm_120\n.pragma \"open\n", "string" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .b8 p[40000]) {}\n",
		    "larger than" },
		{ ".version 8.0\n.target sm_120\n.entry k() .maxntid 0 {}\n",
		    "thread count" },
		{ ".version\n.target sm_120\n", "no value" },
		{ ".version 8.0\n.target\n", "no architecture" },
		{ ".version 8.0\n.target sm_120\n.global .u32 g[0];\n",
		    "array size" },
		{ ".version 8.0\n.target sm_120\n.func f(\n", "not closed" },
		{ ".version 8.0\n.target sm_120\n.global .u32 g;\n"
		  ".global .u64 g;\n", "twice" },
		{ ".version 8.0\n.target sm_120\n.shared .b8 a[1073741824];\n"
		  ".shared .b8 b[1073741824];\n.entry k() { ret; }\n",
		    "too large" },
		/* four 1 GiB arrays would wrap a 32-bit sum */
		{ ".version 8.0\n.target sm_120\n.entry k() {\n"
		  ".shared .b8 a[1073741824];\n.shared .b8 b[1073741824];\n"
		  ".shared .b8 c[1073741824];\n.shared .b8 d[1073741824];\n"
		  ".shared .b8 e[16];\n}\n", "too large" },
	};
	cuda_ptx_info info;
	size_t i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		int rc = cuda_ptx_scan(bad[i].text, strlen(bad[i].text), &info);

		CHECK_EQ(rc, -1);
		if (rc == -1) {
			if (strstr(info.error, bad[i].want) == NULL)
				printf("FAIL scan %zu: \"%s\" lacks \"%s\"\n", i,
				    info.error, bad[i].want);
			CHECK(strstr(info.error, bad[i].want) != NULL);
			CHECK(info.line >= 1);
		}
		CHECK(info.entries == NULL && info.nentries == 0);
	}
	CHECK_EQ(cuda_ptx_scan(NULL, 0, &info), -1);
	/* a debug section is skipped with its braces */
	{
		static const char sect[] = ".version 8.0\n.target sm_120\n"
		    ".section .debug_str { .b8 0 }\n.entry k() { ret; }\n";

		CHECK_EQ(cuda_ptx_scan(sect, sizeof(sect) - 1, &info), 0);
		CHECK_EQ(info.nentries, 1);
		cuda_ptx_free(&info);
	}
	/* a global with values is scanned: the values come with the answer of
	 * the compiler, and a .const object says what it is */
	{
		static const char init[] = ".version 8.0\n.target sm_120\n"
		    ".global .align 4 .u32 g = 3;\n"
		    ".const .align 1 .u8 c[4] = {1, 2, 3, 4};\n"
		    ".global .align 4 .u32 z;\n.entry k() { ret; }\n";

		CHECK_EQ(cuda_ptx_scan(init, sizeof(init) - 1, &info), 0);
		CHECK_EQ(info.nglobals, 3);
		CHECK(info.globals[0].initialized && !info.globals[0].is_const);
		CHECK(info.globals[1].initialized && info.globals[1].is_const);
		CHECK(!info.globals[2].initialized && !info.globals[2].is_const);
		CHECK_EQ(info.globals[1].size, 4);
		cuda_ptx_free(&info);
	}
	/* what a compiler writes at module scope is not refused */
	{
		static const char dbg[] = ".version 8.0\n.file 1 \"a.cu\"\n"
		    ".target sm_120\n.shared .align 4 .b8 buf[1024];\n"
		    ".local .b8 spill[16];\n.entry k() { ret; }\n";

		CHECK_EQ(cuda_ptx_scan(dbg, sizeof(dbg) - 1, &info), 0);
	}
	CHECK_EQ(info.nentries, 1);
	cuda_ptx_free(&info);
	/* A text that is not NUL-terminated is read by its length only. */
	CHECK_EQ(cuda_ptx_scan(".version 8.0\n.target sm_120\nGARBAGE", 26,
	    &info), 0);
	cuda_ptx_free(&info);
}

/* Answers of version 2 that are not good, and the rule each one breaks (and
 * only that one: the offsets are aligned and the numbers in range). */
static const struct {
	const char *text;
	const char *reason;
} bad_v2[] = {
	{ "NVPTXIMG 3\nend\n", "does not start with" },
	{ "NVPTXIMG 0\nend\n", "does not start with" },
	{ "NVPTXIMG 2\n", "no end line" },
	{ "NVPTXIMG 2\nentry k 4 8 0 0\nABCD\n\nend\n", "bad entry line" },
	{ "NVPTXIMG 2\nentry k 4 8 0 0 3\nABCD\nXY\nend\n",
	    "shorter than its entry" },
	{ "NVPTXIMG 2\nentry k 4 8 0 0 65537\nABCD\n\nend\n",
	    "bad entry line" },
	{ "NVPTXIMG 2\nentry k 4 8 0 0 1\nABCD\nX\nend\nextra",
	    "bytes after" },
	{ "NVPTXIMG 1\nmodule 8 8 1\nvar t 0 8 0\n" "entry k 4 8 0 0\nABCD\nend\n", "bad entry line" },
	{ "NVPTXIMG 2\nmodule 8 8\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "bad module line" },
	{ "NVPTXIMG 2\nmodule 0 8 1\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "module line out" },
	{ "NVPTXIMG 2\nmodule 8 6 1\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "module line out" },
	{ "NVPTXIMG 2\nmodule 8 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "module line out" },
	{ "NVPTXIMG 2\nmodule 2147483648 8 1\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "module line out" },
	{ "NVPTXIMG 2\nmodule 16 8 2\nvar t 0 8 0\nvar u 4 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "does not fit" },
	{ "NVPTXIMG 2\nmodule 24 8 2\nvar t 0 16 0\nvar u 8 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "does not fit" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 8 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "does not fit" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 16 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "does not fit" },
	{ "NVPTXIMG 2\nmodule 16 8 1\nvar t 4294967288 16 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "does not fit" },
	{ "NVPTXIMG 2\nmodule 16 8 2\nvar u 8 8 0\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "does not fit" },
	{ "NVPTXIMG 2\nmodule 16 8 2\nvar t 0 8 0\nvar t 8 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "two vars of one name" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 5\n12345\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "values are not its size" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 0 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "does not fit" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 8\n1234567\n" "entry k 4 8 0 0 0\nABCD\n\nend\n",
	    "shorter than its var" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 0\n", "no end line" },
	{ "NVPTXIMG 2\nmodule 8 8 2\nvar t 0 8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "bad var line" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 0 \n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "bad var line" },
	{ "NVPTXIMG 2\nmodule 8 8 1\nvar t 0 -8 0\n" "entry k 4 8 0 0 0\nABCD\n\nend\n", "bad var line" },
};

/* A version 2 answer: the module data region, the values of an object, and
 * the constant data of an entry. */
static void
check_code_parse_v2(void)
{
	static const char good[] = "NVPTXIMG 2\nmodule 40 16 3\n"
	    "var tab 0 16 16\n0123456789abcdef\nvar zeros 16 12 0\n"
	    "var last 32 8 8\nHGFEDCBA\n"
	    "entry vecadd 4 8 16 0 3\nABCD\nXYZ\n"
	    "entry noargs 2 4 0 0 0\nXY\n\nend\n";
	/* constant data only, no module block */
	static const char constonly[] = "NVPTXIMG 2\n"
	    "entry k 4 8 0 0 2\nABCD\nQR\nend\n";
	/* a version 2 answer with nothing in it */
	static const char empty[] = "NVPTXIMG 2\nend\n";
	cuda_code code;
	char diag[256];

	CHECK_EQ(cuda_code_parse((const unsigned char *)good,
	    sizeof(good) - 1, &code, diag, sizeof(diag)), 0);
	CHECK_EQ(code.version, 2);
	CHECK_EQ(code.nvars, 3);
	CHECK_EQ(code.module_bytes, 40);
	CHECK_EQ(code.module_align, 16);
	CHECK_STR(code.vars[0].name, "tab");
	CHECK(code.vars[0].offset == 0 && code.vars[0].size == 16);
	CHECK(code.vars[0].init != NULL &&
	    memcmp(code.vars[0].init, "0123456789abcdef", 16) == 0);
	CHECK_STR(code.vars[1].name, "zeros");
	CHECK(code.vars[1].offset == 16 && code.vars[1].init == NULL);
	CHECK(code.vars[2].offset == 32 &&
	    memcmp(code.vars[2].init, "HGFEDCBA", 8) == 0);
	CHECK_EQ(code.nentries, 2);
	CHECK_EQ(code.entries[0].const_bytes, 3);
	CHECK(memcmp(code.entries[0].const_data, "XYZ", 3) == 0);
	CHECK(memcmp(code.entries[0].code, "ABCD", 4) == 0);
	CHECK_EQ(code.entries[1].const_bytes, 0);
	CHECK(code.entries[1].const_data == NULL);
	cuda_code_free(&code);
	CHECK(code.vars == NULL && code.nvars == 0);
	CHECK_EQ(cuda_code_parse((const unsigned char *)constonly,
	    sizeof(constonly) - 1, &code, diag, sizeof(diag)), 0);
	CHECK(code.nvars == 0 && code.entries[0].const_bytes == 2);
	cuda_code_free(&code);
	CHECK_EQ(cuda_code_parse((const unsigned char *)empty,
	    sizeof(empty) - 1, &code, diag, sizeof(diag)), 0);
	CHECK(code.version == 2 && code.nentries == 0);
	cuda_code_free(&code);
}

static void
check_code_parse(void)
{
	static const char good[] = "NVPTXIMG 1\nentry vecadd 4 8 16 0\nABCD\n"
	    "entry noargs 2 4 0 0\nXY\nend\n";
	static const char *const bad[] = {
		"",
		"NVPTXIMG 1\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nAB\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nABCDE\nend\n",
		"NVPTXIMG 1\nentry k 0 8 0 0\n\nend\n",
		"NVPTXIMG 1\nentry k 4 999 0 0\nABCD\nend\n",
		"NVPTXIMG 1\nentry k x\nend\n",
		"NVPTXIMG 1\nbogus\nend\n",
		"NVPTXIMG 1\nend\ntrailing",
		"NVPTXIMG 1\nentry k 4 8 0 0\nABCD\nend",
	};
	cuda_code code;
	char diag[256];
	size_t i;

	CHECK_EQ(cuda_code_parse((const unsigned char *)good,
	    sizeof(good) - 1, &code, diag, sizeof(diag)), 0);
	CHECK_EQ(code.nentries, 2);
	CHECK_STR(code.entries[0].name, "vecadd");
	CHECK_EQ(code.entries[0].code_bytes, 4);
	CHECK_EQ(code.entries[0].gprs, 8);
	CHECK_EQ(code.entries[0].shared_bytes, 16);
	CHECK(memcmp(code.entries[1].code, "XY", 2) == 0);
	CHECK_EQ(code.version, 1);
	CHECK_EQ(code.nvars, 0);
	cuda_code_free(&code);
	check_code_parse_v2();
	for (i = 0; i < sizeof(bad_v2) / sizeof(bad_v2[0]); i++) {
		diag[0] = '\0';
		CHECK_EQ(cuda_code_parse((const unsigned char *)bad_v2[i].text,
		    strlen(bad_v2[i].text), &code, diag, sizeof(diag)), -1);
		if (strstr(diag, bad_v2[i].reason) == NULL)
			printf("the answer %zu is refused for \"%s\", not for "
			    "\"%s\"\n", i, diag, bad_v2[i].reason);
		CHECK(strstr(diag, bad_v2[i].reason) != NULL);
		CHECK(code.entries == NULL && code.nentries == 0 &&
		    code.vars == NULL && code.nvars == 0);
	}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		diag[0] = '\0';
		CHECK_EQ(cuda_code_parse((const unsigned char *)bad[i],
		    strlen(bad[i]), &code, diag, sizeof(diag)), -1);
		CHECK(diag[0] != '\0');
		CHECK(code.entries == NULL && code.nentries == 0);
	}
	/* diag may be absent */
	CHECK_EQ(cuda_code_parse((const unsigned char *)"x", 1, &code, NULL, 0),
	    -1);
}

static char helper_dir[512];

static void
write_helper(const char *name, const char *body, int mode)
{
	char path[600];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", helper_dir, name);
	f = fopen(path, "w");
	if (f == NULL) {
		CHECK(f != NULL);
		return;
	}
	fputs(body, f);
	fclose(f);
	chmod(path, mode);
}

static void
use_helper(const char *name)
{
	char path[600];

	snprintf(path, sizeof(path), "%s/%s", helper_dir, name);
	setenv("CUDA_NATIVE_PTX_COMPILER", path, 1);
}

static long
elapsed_since(const struct timespec *t0)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	return ((t1.tv_sec - t0->tv_sec) * 1000 +
	    (t1.tv_nsec - t0->tv_nsec) / 1000000);
}

/* The helper's time is bounded, whatever it does, and it gets nothing of
 * our descriptors. */
static void
check_compiler_limits(void)
{
	cuda_code code;
	char diag[256];
	struct timespec t0;
	int fd;

	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "400", 1);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	use_helper("hang-closed.sh");	/* answers, closes, does not exit */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_UNKNOWN);
	CHECK(strstr(diag, "did not exit within 400 ms") != NULL);
	CHECK(strstr(diag, "CUDA_NATIVE_PTX_TIMEOUT_MS") != NULL);
	CHECK(elapsed_since(&t0) < 10000);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	use_helper("hang-open.sh");	/* never answers */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_UNKNOWN);
	CHECK(strstr(diag, "did not finish within 400 ms") != NULL);
	CHECK(elapsed_since(&t0) < 10000);
	/* a value that is not a number is ignored: the helper has its time */
	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "soon", 1);
	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "0", 1);
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	unsetenv("CUDA_NATIVE_PTX_TIMEOUT_MS");
	/* a descriptor of ours that is not close-on-exec is not the helper's */
	fd = open("/dev/null", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(dup2(fd, 9) == 9);	/* dup2 clears close-on-exec */
	use_helper("leak.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	close(9);
	close(fd);
}

static void
check_compiler(void)
{
	cuda_code code;
	char diag[256];
	char *big;
	size_t n = 3 * 1024 * 1024;

	write_helper("ok.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	write_helper("sm.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "if [ \"$1 $2\" != \"--sm 120\" ]; then echo wrong args >&2; exit 3; fi\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	write_helper("refuse.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "echo 'line 3: unsupported instruction foo' >&2\nexit 1\n", 0755);
	write_helper("quiet-refuse.sh", "#!/bin/sh\ncat >/dev/null\nexit 2\n", 0755);
	write_helper("garbage.sh", "#!/bin/sh\ncat >/dev/null\necho nonsense\n", 0755);
	write_helper("early.sh", "#!/bin/sh\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\nexit 0\n", 0755);
	write_helper("crash.sh", "#!/bin/sh\ncat >/dev/null\nkill -9 $$\n", 0755);
	write_helper("noexec.txt", "not a program\n", 0644);
	write_helper("hang-closed.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n"
	    "exec <&- >&- 2>&-\nsleep 30\n", 0755);
	write_helper("hang-open.sh", "#!/bin/sh\nsleep 30\n", 0755);
	write_helper("leak.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "if ( exec 3<&9 ) 2>/dev/null; then echo 'fd 9 leaked' >&2; exit 4; fi\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	big = malloc(n);
	memset(big, ' ', n);

	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	CHECK_EQ(code.nentries, 1);
	cuda_code_free(&code);
	/* the helper gets the sm and a large input does not deadlock */
	use_helper("sm.sh");
	CHECK_EQ(cuda_compiler_compile(big, n, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* the helper that answers without reading its input */
	use_helper("early.sh");
	CHECK_EQ(cuda_compiler_compile(big, n, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* empty input */
	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("", 0, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* wrong sm reaches the helper, which refuses */
	use_helper("sm.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 90, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "wrong args") != NULL);
	/* the helper refuses: its stderr is the diagnostic */
	use_helper("refuse.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "unsupported instruction foo") != NULL);
	CHECK(strchr(diag, '\n') == NULL);
	use_helper("quiet-refuse.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "refused") != NULL);
	/* the helper answers nonsense */
	use_helper("garbage.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_IMAGE);
	CHECK(diag[0] != '\0');
	/* the helper dies by a signal */
	use_helper("crash.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	/* the helper is missing */
	setenv("CUDA_NATIVE_PTX_COMPILER", "/nonexistent/nvptx-compile", 1);
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	CHECK(strstr(diag, "not installed") != NULL);
	/* the helper is a file that is not executable */
	use_helper("noexec.txt");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	CHECK(strstr(diag, "not executable") != NULL);
	CHECK(strstr(diag, "not installed") == NULL);
	/* the diagnostic buffer may be absent */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, NULL, 0),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	check_compiler_limits();
	unsetenv("CUDA_NATIVE_PTX_COMPILER");
	free(big);
}

/* ---- the scripted compute interface of libnvrm ------------------------------ */

static struct {
	int fail_open, fail_kernel, fail_launch, fail_wait;
	int fail_close, fail_destroy;
	uint64_t last_wait_ns;
	uint32_t last_kernel_size, last_launch_size;
	unsigned opens, closes, kernels, destroyed, launches, waits;
	nvrm_compute_launch_params last;
	unsigned char param_copy[64];
	char kernel_names[4][64];
	uint32_t last_param_bytes;
	uint32_t last_shared;
	char const_seen[8];		/* the constant data the kernel got */
	size_t const_bytes;
	const char *msg;
} script;

static int
s_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	(void)cl;
	(void)dev;
	script.opens++;
	if (script.fail_open != 0)
		return (script.fail_open);
	*cp = (nvrm_compute *)&script;
	return (NVRM_OK);
}

static int
s_close(nvrm_compute *c)
{
	(void)c;
	script.closes++;
	return (script.fail_close);
}

static int
s_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	(void)c;
	if (script.fail_kernel != 0 && p->code_bytes > 0 &&
	    strcmp(p->name, "noargs") == 0)
		return (script.fail_kernel);
	if (script.kernels < 4)
		snprintf(script.kernel_names[script.kernels], 64, "%s", p->name);
	script.kernels++;
	script.last_kernel_size = p->size;
	script.last_param_bytes = p->param_bytes;
	script.last_shared = p->shared_bytes;
	if (strcmp(p->name, "vecadd") == 0) {
		script.const_bytes = p->const_bytes;
		memset(script.const_seen, 0, sizeof(script.const_seen));
		if (p->const_data != NULL &&
		    p->const_bytes < sizeof(script.const_seen))
			memcpy(script.const_seen, p->const_data,
			    p->const_bytes);
	}
	*kp = (nvrm_compute_kernel *)(uintptr_t)(0x1000 + script.kernels);
	return (NVRM_OK);
}

static int
s_kernel_destroy(nvrm_compute_kernel *k)
{
	(void)k;
	script.destroyed++;
	return (script.fail_destroy);
}

static int
s_launch(nvrm_compute *c, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p)
{
	(void)c;
	(void)k;
	script.launches++;
	script.last_launch_size = p->size;
	script.last = *p;
	if (p->param_bytes <= sizeof(script.param_copy))
		memcpy(script.param_copy, p->params, p->param_bytes);
	return (script.fail_launch);
}

static int
s_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	(void)c;
	script.last_wait_ns = timeout_ns;
	script.waits++;
	return (script.fail_wait);
}

static const char *
s_errmsg(const nvrm_compute *c)
{
	(void)c;
	return (script.msg);
}

static const cuda_nvrm_compute_api scripted = {
	.open = s_open, .close = s_close, .kernel_create = s_kernel_create,
	.kernel_destroy = s_kernel_destroy, .launch = s_launch,
	.wait = s_wait, .errmsg = s_errmsg
};

/* The nvrm launch ops against the scripted interface: what each test needs. */
static struct {
	const cuda_launch_ops *ops;
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
	void *ctx;
} nv;

static const char nv_answer[] = "NVPTXIMG 1\nentry vecadd 4 8 16 0\nABCD\n"
    "entry noargs 2 4 0 0\nXY\nentry packed 2 4 0 0\nZZ\nend\n";

static void
nv_setup(void)
{
	nv.ops = cuda_nvrm_test_launch_ops();
	CHECK(nv.ops != NULL && nv.ops->needs_code == 1);
	nv_image_make(&nv.info, &nv.code, &nv.image, vecadd_ptx, nv_answer);
	CHECK_EQ(cuda_nvrm_test_context(&nv.ctx), CUDA_SUCCESS);
}

static void
nv_fresh_context(void)
{
	free(nv.ctx);
	nv.ctx = NULL;
	CHECK_EQ(cuda_nvrm_test_context(&nv.ctx), CUDA_SUCCESS);
}

static void
nv_teardown(void)
{
	free(nv.ctx);	/* null after a destroy */
	cuda_ptx_free(&nv.info);
	cuda_code_free(&nv.code);
}

/* A load that must fail with a result; the module stays null. */
static void
nv_load_fails(CUresult want)
{
	void *mod = NULL;

	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod), want);
	CHECK(mod == NULL);
}

static void
check_nvrm_no_interface(void)
{
	/* No compute interface: the library has none and none is bound. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "/nonexistent/libnvrm.so.1", 1);
	nv_load_fails(CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "/nonexistent/libnvrm.so.1") !=
	    NULL);
	CHECK_EQ(nv.ops->ready(), CUDA_ERROR_NOT_SUPPORTED);
	/* A libnvrm without the calls: libc has no nvrm_compute_open. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "libc.so.7", 1);
	nv_load_fails(CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "nvrm_compute_*") != NULL);
	unsetenv("CUDA_NATIVE_NVRM_LIBRARY");
}

static void
check_nvrm_arguments(void)
{
	cuda_launch_request req;
	void *mod = NULL;

	CHECK_EQ(nv.ops->module_load(NULL, &nv.image, &mod),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(nv.ops->module_load(nv.ctx, NULL, &mod),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	nv.image.code = NULL;
	nv_load_fails(CUDA_ERROR_INVALID_VALUE);
	nv.image.code = &nv.code;
	CHECK_EQ(nv.ops->module_unload(NULL), CUDA_ERROR_INVALID_VALUE);
	memset(&req, 0, sizeof(req));
	CHECK_EQ(nv.ops->launch(nv.ctx, NULL, &req), CUDA_ERROR_INVALID_VALUE);
}

/* Each RM status the queue can answer with, and the result it becomes. */
static void
check_nvrm_open_failures(void)
{
	static const struct {
		int status;
		CUresult want;
	} cases[] = {
		{ NVRM_E_NOMEM, CUDA_ERROR_OUT_OF_MEMORY },
		{ NVRM_E_INVAL, CUDA_ERROR_INVALID_VALUE },
		{ NVRM_E_NOTSUP, CUDA_ERROR_NOT_SUPPORTED },
		{ NVRM_E_IO, CUDA_ERROR_LAUNCH_FAILED },
		{ NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT }
	};
	size_t i;

	script.msg = "scripted refusal";
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		script.fail_open = cases[i].status;
		nv_load_fails(cases[i].want);
		CHECK(strstr(cudaNativeFailureReason(),
		    "refused the compute call") != NULL);
	}
	script.fail_open = 0;
}

static void
check_nvrm_kernel_failures(void)
{
	char diag[128];

	/* a kernel cannot be created: the ones made before are destroyed */
	script.fail_kernel = NVRM_E_RANGE;
	script.kernels = script.destroyed = 0;
	nv_load_fails(CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.kernels, script.destroyed);
	CHECK_STR(cudaNativeFailureReason(), "scripted refusal");
	script.fail_kernel = 0;
	/* a kernel of the module has no code */
	free(nv.code.entries[1].code);
	nv.code.entries[1].code = NULL;
	snprintf(nv.code.entries[1].name, sizeof(nv.code.entries[1].name),
	    "zzz");
	script.kernels = script.destroyed = 0;
	nv_load_fails(CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(script.kernels, script.destroyed);
	cuda_code_free(&nv.code);
	CHECK_EQ(cuda_code_parse((const unsigned char *)nv_answer,
	    sizeof(nv_answer) - 1, &nv.code, diag, sizeof(diag)), 0);
	nv.image.code = &nv.code;
}

static void
check_nvrm_launch_failures(void *mod, cuda_launch_request *req)
{
	static const struct {
		int launch, wait;
		CUresult want;
	} cases[] = {
		{ NVRM_E_IO, 0, CUDA_ERROR_LAUNCH_FAILED },
		{ NVRM_E_NOMEM, 0, CUDA_ERROR_OUT_OF_MEMORY },
		{ 0, NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT },
		{ 0, NVRM_E_LOST, CUDA_ERROR_LAUNCH_FAILED }
	};
	cuda_ptx_entry stranger;
	size_t i;

	/* a launch of an entry the module does not hold */
	memset(&stranger, 0, sizeof(stranger));
	req->entry = &stranger;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, req), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &(cuda_launch_request){ 0 }),
	    CUDA_ERROR_INVALID_VALUE);
	req->entry = &nv.info.entries[0];
	/* the launch fails, or the wait fails */
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		script.fail_launch = cases[i].launch;
		script.fail_wait = cases[i].wait;
		CHECK_EQ(nv.ops->launch(nv.ctx, mod, req), cases[i].want);
	}
	script.fail_launch = script.fail_wait = 0;
}

/*
 * The queue and the kernels are gone whatever libnvrm answers on the way out
 * (nvrm_compute_close and nvrm_compute_kernel_destroy report that the work
 * may not have run): the answer reaches the caller, and nothing leaks.
 */
static void
check_nvrm_teardown_errors(void)
{
	void *mod = NULL;
	static const struct {
		int rc;
		CUresult want;
	} cases[] = {
		{ NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT },
		{ NVRM_E_LOST, CUDA_ERROR_LAUNCH_FAILED }
	};
	unsigned i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		nv_fresh_context();
		script.kernels = script.destroyed = script.closes = 0;
		CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod),
		    CUDA_SUCCESS);
		script.fail_destroy = cases[i].rc;
		CHECK_EQ(nv.ops->module_unload(mod), cases[i].want);
		/* all the kernels were destroyed, not only up to the first */
		CHECK_EQ(script.destroyed, script.kernels);
		script.fail_destroy = 0;
		script.fail_close = cases[i].rc;
		CHECK_EQ(cuda_nvrm_test_destroy(nv.ctx), cases[i].want);
		CHECK_EQ(script.closes, 1);
		script.fail_close = 0;
		nv.ctx = NULL;
	}
}

static void
check_nvrm_good_path(void)
{
	cuda_launch_request req;
	unsigned char params[28];
	void *mod = NULL, *mod2 = NULL;

	nv_fresh_context();	/* its queue is not open yet */
	script.kernels = script.destroyed = script.opens = 0;
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod), CUDA_SUCCESS);
	CHECK(mod != NULL);
	CHECK_EQ(script.opens, 1);
	CHECK_EQ(script.kernels, 3);
	CHECK_STR(script.kernel_names[0], "vecadd");
	/* the second module uses the queue of the first */
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod2), CUDA_SUCCESS);
	CHECK_EQ(script.opens, 1);
	CHECK_EQ(nv.ops->module_unload(mod2), CUDA_SUCCESS);
	memset(&req, 0, sizeof(req));
	memset(params, 7, sizeof(params));
	req.entry = &nv.info.entries[0];
	req.grid[0] = 4; req.grid[1] = 2; req.grid[2] = 1;
	req.block[0] = 128; req.block[1] = 1; req.block[2] = 1;
	req.shared_bytes = 64;
	req.params = params;
	req.param_bytes = sizeof(params);
	script.launches = script.waits = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(script.launches, 1);
	CHECK_EQ(script.waits, 1);
	/* libnvrm's structures carry their size; the wait has no deadline of
	 * ours (0 would be the library's default of two seconds) */
	CHECK_EQ(script.last_launch_size, sizeof(nvrm_compute_launch_params));
	CHECK_EQ(script.last_kernel_size, sizeof(nvrm_compute_kernel_params));
	CHECK(script.last_wait_ns == UINT64_MAX);
	CHECK_EQ(script.last.grid[0], 4);
	CHECK_EQ(script.last.grid[1], 2);
	CHECK_EQ(script.last.block[0], 128);
	CHECK_EQ(script.last.shared_bytes, 64);
	CHECK_EQ(script.last.param_bytes, sizeof(params));
	CHECK(memcmp(script.param_copy, params, sizeof(params)) == 0);
	check_nvrm_launch_failures(mod, &req);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	/* destroying the context closes its queue */
	CHECK_EQ(nv.ops->ready(), CUDA_SUCCESS);
	script.closes = 0;
	CHECK_EQ(cuda_nvrm_test_destroy(nv.ctx), CUDA_SUCCESS);
	CHECK_EQ(script.closes, 1);
	nv.ctx = NULL;
	CHECK_EQ(cuda_nvrm_test_destroy(NULL), CUDA_ERROR_INVALID_VALUE);
	check_nvrm_teardown_errors();
}

/* The module data region and the constant data of a version 2 answer reach
 * libnvrm: the kernel gets the constant data, a launch gets the address of
 * the region, and a launch without one is refused. */
static void
check_nvrm_module_data(void)
{
	static const char answer[] = "NVPTXIMG 2\nmodule 16 8 1\n"
	    "var t 0 16 0\nentry vecadd 4 8 16 0 3\nABCD\nXYZ\n"
	    "entry noargs 2 4 0 0 0\nXY\n\n"
	    "entry packed 2 4 0 0 0\nZZ\n\nend\n";
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
	cuda_launch_request req;
	unsigned char params[28];
	void *mod = NULL;

	nv_image_make(&info, &code, &image, vecadd_ptx, answer);
	nv_fresh_context();
	script.kernels = script.destroyed = 0;
	CHECK_EQ(nv.ops->module_load(nv.ctx, &image, &mod), CUDA_SUCCESS);
	CHECK_EQ(script.kernels, 3);
	/* the kernel with constant data was given it */
	CHECK_EQ(script.const_bytes, 3);
	CHECK_STR(script.const_seen, "XYZ");
	memset(&req, 0, sizeof(req));
	memset(params, 1, sizeof(params));
	req.entry = &info.entries[0];
	req.grid[0] = req.grid[1] = req.grid[2] = 1;
	req.block[0] = req.block[1] = req.block[2] = 1;
	req.params = params;
	req.param_bytes = sizeof(params);
	/* no address for the region: refused, nothing launched */
	script.launches = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "data region") != NULL);
	CHECK_EQ(script.launches, 0);
	/* the other kernel of the module is refused the same way */
	req.entry = &info.entries[1];
	req.params = NULL;
	req.param_bytes = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.launches, 0);
	req.module_data = 0x7000cafe000ULL;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	script.launches = 0;
	req.entry = &info.entries[0];
	req.params = params;
	req.param_bytes = sizeof(params);
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(script.launches, 1);
	CHECK(script.last.module_data_va == 0x7000cafe000ULL);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	cuda_ptx_free(&info);
	cuda_code_free(&code);
}

static void
check_nvrm_launch(void)
{
	nv_setup();
	check_nvrm_no_interface();
	cudaNvrmBindComputeApi(NULL);	/* a null table binds nothing */
	cudaNvrmBindComputeApi(&scripted);
	check_nvrm_arguments();
	check_nvrm_open_failures();
	check_nvrm_kernel_failures();
	check_nvrm_good_path();
	check_nvrm_module_data();
	nv_teardown();
}

/* ---- the module API on the fake backend ---------------------------------- */

static void
check_preinit(void)
{
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr p;
	size_t n;

	CHECK_EQ(cuModuleLoadData(&m, vecadd_ptx), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleLoadDataEx(&m, vecadd_ptx, 0, NULL, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleUnload((CUmodule)(void *)&n), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleGetFunction(&f, (CUmodule)(void *)&n, "k"),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleGetGlobal(&p, &n, (CUmodule)(void *)&n, "g"),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(LAUNCH((CUfunction)(void *)&n, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL), CUDA_ERROR_NOT_INITIALIZED);
}

static void
check_names_and_errors(void)
{
	const char *s;
	static const CUresult codes[] = {
		CUDA_ERROR_INVALID_IMAGE, CUDA_ERROR_INVALID_PTX,
		CUDA_ERROR_JIT_COMPILER_NOT_FOUND,
		CUDA_ERROR_INVALID_HANDLE, CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES,
		CUDA_ERROR_LAUNCH_TIMEOUT, CUDA_ERROR_LAUNCH_FAILED
	};
	size_t i;

	CHECK_EQ(CUDA_ERROR_INVALID_IMAGE, 200);
	CHECK_EQ(CUDA_ERROR_INVALID_PTX, 218);
	CHECK_EQ(CUDA_ERROR_JIT_COMPILER_NOT_FOUND, 221);
	CHECK_EQ(CUDA_ERROR_INVALID_HANDLE, 400);
	CHECK_EQ(CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES, 701);
	CHECK_EQ(CUDA_ERROR_LAUNCH_TIMEOUT, 702);
	CHECK_EQ(CUDA_ERROR_LAUNCH_FAILED, 719);
	for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		CHECK_EQ(cuGetErrorName(codes[i], &s), CUDA_SUCCESS);
		CHECK(s != NULL && strncmp(s, "CUDA_ERROR_", 11) == 0);
		CHECK_EQ(cuGetErrorString(codes[i], &s), CUDA_SUCCESS);
		CHECK(s != NULL && *s != '\0');
	}
}

static CUmodule
load(const char *text)
{
	CUmodule m = NULL;

	CHECK_EQ(cuModuleLoadData(&m, text), CUDA_SUCCESS);
	return (m);
}

/* What the module tests share: a context, a module and its functions. */
static struct {
	CUcontext ctx, ctx2;
	CUmodule m;
	CUfunction f, fnoargs, fpacked;
	CUdeviceptr da, db, dc;
	uint64_t pa, pb, pc;
	uint32_t pn;
	void *kp[4];
} fx;

#define OK_LAUNCH(f, kp) LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, kp, NULL)

static void
fx_setup(void)
{
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fx.ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	cuda_fake_set_executor(executor, NULL);
	fx.m = load(vecadd_ptx);
	CHECK(fx.m != NULL);
	CHECK_EQ(cuModuleGetFunction(&fx.f, fx.m, "vecadd"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&fx.fnoargs, fx.m, "noargs"),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&fx.fpacked, fx.m, "packed"),
	    CUDA_SUCCESS);
	fx.pn = 300;
	fx.kp[0] = &fx.pa;
	fx.kp[1] = &fx.pb;
	fx.kp[2] = &fx.pc;
	fx.kp[3] = &fx.pn;
}

static unsigned
vecadd_mismatches(const float *a, const float *b, const float *c)
{
	unsigned i, bad = 0;

	for (i = 0; i < 300; i++)
		if (c[i] != a[i] + b[i])
			bad++;
	return (bad);
}

/* Vector add through the whole path, in both forms of the parameters. */
static void
check_vecadd(void)
{
	float ha[300], hb[300], hc[300];
	unsigned char buf[28];
	void *extra[5];
	size_t sz = sizeof(buf);
	unsigned i, before = cuda_fake_launch_count();

	CHECK_EQ(cuMemAlloc(&fx.da, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.db, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.dc, sizeof(hc)), CUDA_SUCCESS);
	for (i = 0; i < 300; i++) {
		ha[i] = (float)i;
		hb[i] = (float)(2 * i + 1);
		hc[i] = -1.0f;
	}
	CHECK_EQ(cuMemcpyHtoD(fx.da, ha, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.db, hb, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	fx.pa = fx.da; fx.pb = fx.db; fx.pc = fx.dc;
	seen.run_vecadd = 1;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(seen.grid[0], 2);
	CHECK_EQ(seen.block[0], 256);
	CHECK_EQ(seen.param_bytes, 28);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	/* the same launch through the packed buffer ("extra") */
	memset(hc, 0, sizeof(hc));
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	memcpy(buf + 0, &fx.pa, 8);
	memcpy(buf + 8, &fx.pb, 8);
	memcpy(buf + 16, &fx.pc, 8);
	memcpy(buf + 24, &fx.pn, 4);
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = buf;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	seen.run_vecadd = 0;
	CHECK_EQ(cuMemFree(fx.da), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.db), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.dc), CUDA_SUCCESS);
}

/* A global starts as zeros even when fresh device memory holds garbage, and
 * the caller cannot free it: the module owns it. */
static void
check_global_ownership(void)
{
	CUdeviceptr g = 0;
	size_t gbytes = 0;
	unsigned char r[16], zeros[16];
	CUmodule m2 = NULL;

	cuda_fake_set_poison(1);
	CHECK_EQ(cuModuleLoadData(&m2, vecadd_ptx), CUDA_SUCCESS);
	cuda_fake_set_poison(0);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, m2, "counter"), CUDA_SUCCESS);
	memset(zeros, 0, sizeof(zeros));
	memset(r, 0xee, sizeof(r));
	CHECK_EQ(cuMemcpyDtoH(r, g, 16), CUDA_SUCCESS);
	CHECK(memcmp(r, zeros, 16) == 0);
	CHECK_EQ(cuMemFree(g), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "module frees it") != NULL);
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
}

static void
check_globals(void)
{
	CUdeviceptr g = 0, g2 = 0;
	size_t gbytes = 0, b2 = 0;
	unsigned char w[16], r[16];

	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"), CUDA_SUCCESS);
	CHECK(g != 0);
	CHECK_EQ(gbytes, 16);
	CHECK_EQ(cuModuleGetGlobal(&g2, NULL, fx.m, "flag"), CUDA_SUCCESS);
	CHECK(g2 != 0 && g2 != g);
	CHECK_EQ(cuModuleGetGlobal(NULL, &b2, fx.m, "flag"), CUDA_SUCCESS);
	CHECK_EQ(b2, 4);
	/* the global is device memory: it can be written and read */
	memset(w, 0x5a, sizeof(w));
	CHECK_EQ(cuMemcpyHtoD(g, w, 16), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(r, g, 16), CUDA_SUCCESS);
	CHECK(memcmp(w, r, 16) == 0);
}

/* The no-argument and the packed kernels: what reaches the executor. */
static void
check_param_layouts(void)
{
	unsigned char pack[24], flag = 0xee;
	uint64_t ptr = 0x1122334455667788ULL;
	void *pk[3], *extra[1];

	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 0);
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, fx.kp), CUDA_SUCCESS);
	extra[0] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	memset(pack, 0xab, sizeof(pack));
	pk[0] = pack; pk[1] = &flag; pk[2] = &ptr;
	CHECK_EQ(LAUNCH(fx.fpacked, 1, 1, 1, 32, 1, 1, 128, NULL, pk, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 40);
	CHECK_EQ(seen.params[0], 0xab);
	CHECK_EQ(seen.params[23], 0xab);
	CHECK_EQ(seen.params[24], 0xee);
	CHECK_EQ(seen.params[25], 0);
	CHECK(memcmp(seen.params + 32, &ptr, 8) == 0);
	CHECK_EQ(seen.shared, 128);
	/* the executor's failure is the launch's failure */
	seen.result = CUDA_ERROR_LAUNCH_FAILED;
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_ERROR_LAUNCH_FAILED);
	seen.result = CUDA_SUCCESS;
}

static void
check_no_context(void)
{
	CUmodule m2 = NULL;
	size_t sz;

	CHECK_EQ(cuModuleLoadData(&m2, vecadd_ptx), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(OK_LAUNCH((CUfunction)(void *)&sz, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
}

static void
check_argument_refusals(void)
{
	CUmodule m2 = NULL;
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0;

	CHECK_EQ(cuModuleLoadData(NULL, vecadd_ptx), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadData(&m2, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(NULL, vecadd_ptx, 0, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetFunction(NULL, fx.m, "vecadd"),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetGlobal(NULL, NULL, fx.m, "counter"),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, NULL),
	    CUDA_ERROR_INVALID_VALUE);
}

static void
check_image_refusals(void)
{
	static const struct {
		const char *image;
		CUresult want;
		const char *reason;
	} cases[] = {
		{ "this is not PTX", CUDA_ERROR_INVALID_PTX, "PTX line" },
		{ "", CUDA_ERROR_INVALID_PTX, "PTX line" },
		{ "\x7f" "ELF.....", CUDA_ERROR_NOT_SUPPORTED, "cubin" },
		{ "\x50\xed\x55\xba....", CUDA_ERROR_NOT_SUPPORTED,
		    "fat binary" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .u32 a) {\n",
		    CUDA_ERROR_INVALID_PTX, "not closed" },
		/* the values need the module data of the compiler's answer,
		 * which a provider that runs no code never has */
		{ ".version 8.0\n.target sm_120\n.global .u32 g = 3;\n",
		    CUDA_ERROR_NOT_SUPPORTED, "no module data" }
	};
	CUmodule m2 = NULL;
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		m2 = NULL;
		CHECK_EQ(cuModuleLoadData(&m2, cases[i].image), cases[i].want);
		CHECK(m2 == NULL);
		CHECK(strstr(cudaNativeFailureReason(), cases[i].reason) !=
		    NULL);
	}
}

static void
check_jit_options(void)
{
	char errlog[200];
	CUjit_option opts[2];
	void *vals[2];
	CUmodule m2 = NULL;

	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1, opts, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1000, opts, vals),
	    CUDA_ERROR_INVALID_VALUE);
	errlog[0] = '\0';
	opts[0] = CU_JIT_ERROR_LOG_BUFFER;
	vals[0] = errlog;
	opts[1] = CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES;
	vals[1] = (void *)(uintptr_t)sizeof(errlog);
	CHECK_EQ(cuModuleLoadDataEx(&m2, "garbage", 2, opts, vals),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(errlog, "PTX line") != NULL);
	/* a log buffer of one byte holds the end only */
	vals[1] = (void *)(uintptr_t)1;
	errlog[0] = 'x';
	CHECK_EQ(cuModuleLoadDataEx(&m2, "garbage", 2, opts, vals),
	    CUDA_ERROR_INVALID_PTX);
	CHECK_EQ(errlog[0], 0);
	/* other options are accepted, and a good module loads */
	opts[0] = CU_JIT_OPTIMIZATION_LEVEL;
	vals[0] = (void *)(uintptr_t)4;
	opts[1] = CU_JIT_TARGET;
	vals[1] = (void *)(uintptr_t)120;
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 2, opts, vals),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
}

static void
check_name_and_handle_refusals(void)
{
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0, sz;
	CUmodule bogus = (CUmodule)(void *)&sz;

	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "nothing"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "vecadd "),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "nothing"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "elsewhere"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetFunction(&f2, NULL, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, NULL, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetFunction(&f2, bogus, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, bogus, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleUnload(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleUnload(bogus), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH(NULL, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH((CUfunction)(void *)&sz, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
}

/* The "extra" list, each way it can be wrong. */
static void
check_extra_refusals(void)
{
	unsigned char buf[28], padded[32];
	size_t sz = 28;
	void *extra[5], *endless[18];
	unsigned j;
	static const struct {
		size_t size;
		int null_buffer, key2_end, key2_unknown, size_null;
	} cases[] = {
		{ 27, 0, 0, 0, 0 },	/* too small */
		{ 28, 1, 0, 0, 0 },	/* a null buffer */
		{ 28, 0, 1, 0, 0 },	/* a pointer and no size */
		{ 28, 0, 0, 0, 1 },	/* a size that is not there */
		{ 28, 0, 0, 1, 0 }	/* an unknown key */
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		sz = cases[i].size;
		extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
		extra[1] = cases[i].null_buffer ? NULL : buf;
		extra[2] = cases[i].key2_end ? CU_LAUNCH_PARAM_END :
		    cases[i].key2_unknown ? (void *)(uintptr_t)0x77 :
		    CU_LAUNCH_PARAM_BUFFER_SIZE;
		extra[3] = cases[i].size_null ? NULL : &sz;
		extra[4] = CU_LAUNCH_PARAM_END;
		CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
		    CUDA_ERROR_INVALID_VALUE);
	}
	extra[0] = CU_LAUNCH_PARAM_END;	/* nothing given at all */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_ERROR_INVALID_VALUE);
	/* a buffer padded past the last parameter is a struct's size: fine */
	sz = 32;
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = padded;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 28);
	sz = 28;
	for (j = 0; j < 18; j += 2) {
		endless[j] = CU_LAUNCH_PARAM_BUFFER_SIZE;
		endless[j + 1] = &sz;
	}
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, endless),
	    CUDA_ERROR_INVALID_VALUE);	/* no end */
}

static void
check_param_refusals(void)
{
	void *kp[4];

	CHECK_EQ(OK_LAUNCH(fx.f, NULL), CUDA_ERROR_INVALID_VALUE);
	memcpy(kp, fx.kp, sizeof(kp));
	kp[2] = NULL;	/* a null element */
	CHECK_EQ(OK_LAUNCH(fx.f, kp), CUDA_ERROR_INVALID_VALUE);
	/* both forms */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, fx.kp, kp),
	    CUDA_ERROR_INVALID_VALUE);
	check_extra_refusals();
}

/* Each launch configuration: the function it names and what comes back. */
static void
check_config_table(void)
{
	static const struct {
		unsigned gx, gy, gz, bx, by, bz, shared;
		int noargs;
		CUresult want;
	} t[] = {
		{ 0, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 0, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 0, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 0, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 0, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 0x80000000U, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 65536, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 65536, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1025, 1, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1025, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 65, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 64, 64, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0xffffffffU, 0xffffffffU, 64, 0, 1,
		    CUDA_ERROR_INVALID_VALUE },	/* no overflow */
		{ 1, 1, 1, 257, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 256, 1, 1, 0, 0, CUDA_SUCCESS },	/* .maxntid */
		{ 1, 1, 1, 1024, 1, 1, 0, 1, CUDA_SUCCESS },	/* device's */
		{ 1, 1, 1, 1, 1, 1, 100 * 1024, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024 + 1, 0,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },	/* static counts */
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024, 0, CUDA_SUCCESS },
		{ 1, 1, 1, 1, 1, 1, 0xffffffffU, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES }
	};
	size_t i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		CUresult r = LAUNCH(t[i].noargs ? fx.fnoargs : fx.f, t[i].gx,
		    t[i].gy, t[i].gz, t[i].bx, t[i].by, t[i].bz, t[i].shared,
		    NULL, t[i].noargs ? NULL : fx.kp, NULL);

		if (r != t[i].want)
			printf("FAIL config row %zu: %d, want %d\n", i, (int)r,
			    (int)t[i].want);
		CHECK_EQ(r, t[i].want);
	}
}

static void
check_config_refusals(void)
{
	unsigned before;
	size_t sz;

	check_config_table();
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 65, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "blockDimZ is 65") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 0, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "gridDimY is zero") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 64, 64, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "more threads than the "
	    "device") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0,
	    (CUstream)(void *)&sz, NULL, NULL), CUDA_ERROR_NOT_SUPPORTED);
	/* a refused launch reaches no executor */
	before = cuda_fake_launch_count();
	CHECK_EQ(LAUNCH(fx.f, 0, 1, 1, 1, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_fake_launch_count(), before);
}

/* Unload, a second unload, and what the handles of a gone module do. */
static void
check_unload(void)
{
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0;
	CUmodule m2;

	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fx.ctx2, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx2), CUDA_SUCCESS);	/* another context */
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(fx.m), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(fx.m), CUDA_ERROR_INVALID_HANDLE);	/* twice */
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH(fx.f, fx.kp), CUDA_ERROR_INVALID_HANDLE);
	/* the global is freed with the module: its address is gone */
	CHECK(cuMemFree(g) != CUDA_SUCCESS);
	/* destroying the context unloads its modules */
	CHECK_EQ(cuCtxSetCurrent(fx.ctx2), CUDA_SUCCESS);
	m2 = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&f2, m2, "noargs"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fx.ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m2), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	CHECK_EQ(OK_LAUNCH(f2, NULL), CUDA_ERROR_INVALID_HANDLE);
}

static void
check_module_api(void)
{
	CUmodule many[8];
	int j;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_no_context();
	fx_setup();
	check_vecadd();
	check_globals();
	check_global_ownership();
	check_param_layouts();
	check_argument_refusals();
	check_image_refusals();
	check_jit_options();
	check_name_and_handle_refusals();
	check_param_refusals();
	check_config_refusals();
	check_unload();
	/* many modules, then the context goes with them */
	for (j = 0; j < 8; j++)
		many[j] = load(vecadd_ptx);
	CHECK_EQ(cuModuleUnload(many[3]), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(many[7]), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fx.ctx), CUDA_SUCCESS);
	cuda_fake_set_executor(NULL, NULL);
}

/* ---- a launch in flight ------------------------------------------------------ */

static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int entered, released, unloaded;
	CUcontext ctx;
	CUmodule module;
	CUfunction function;
	CUresult launch_result;
} fl = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, NULL,
    NULL, NULL, CUDA_ERROR_UNKNOWN };

/* The executor of a kernel that runs until the test lets it go. */
static CUresult
blocking_executor(const cuda_launch_request *r, void *user)
{
	(void)r;
	(void)user;
	pthread_mutex_lock(&fl.lock);
	fl.entered = 1;
	pthread_cond_broadcast(&fl.cond);
	while (!fl.released)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	return (CUDA_SUCCESS);
}

static void *
launch_thread(void *arg)
{
	(void)arg;
	cuCtxSetCurrent(fl.ctx);
	fl.launch_result = OK_LAUNCH(fl.function, NULL);
	return (NULL);
}

static void *
unload_thread(void *arg)
{
	(void)arg;
	cuModuleUnload(fl.module);
	pthread_mutex_lock(&fl.lock);
	fl.unloaded = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	return (NULL);
}

/* A long kernel blocks no other module call, and the unload of its module
 * waits for it. */
static void
check_launch_in_flight(void)
{
	pthread_t launcher, unloader;
	struct timespec pause = { 0, 200 * 1000 * 1000 };
	CUfunction other = NULL;
	CUdeviceptr g = 0;
	int unloaded_early;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fl.ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fl.ctx), CUDA_SUCCESS);
	fl.module = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&fl.function, fl.module, "noargs"),
	    CUDA_SUCCESS);
	cuda_fake_set_executor(blocking_executor, NULL);
	CHECK_EQ(pthread_create(&launcher, NULL, launch_thread, NULL), 0);
	pthread_mutex_lock(&fl.lock);
	while (!fl.entered)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	/* the kernel is running: other module calls do not wait for it */
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&g, NULL, fl.module, "counter"), CUDA_SUCCESS);
	CHECK_EQ(pthread_create(&unloader, NULL, unload_thread, NULL), 0);
	nanosleep(&pause, NULL);
	pthread_mutex_lock(&fl.lock);
	unloaded_early = fl.unloaded;
	fl.released = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	CHECK_EQ(unloaded_early, 0);	/* the unload waited for the launch */
	pthread_join(launcher, NULL);
	pthread_join(unloader, NULL);
	CHECK_EQ(fl.launch_result, CUDA_SUCCESS);
	CHECK_EQ(fl.unloaded, 1);
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fl.ctx), CUDA_SUCCESS);
}

/* .reqntid is the exact block; a module-scope .shared counts toward every
 * kernel. */
static const char shape_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".shared .align 4 .b8 big[65536];\n"
    ".visible .entry reqk() .reqntid 64, 2, 1 { ret; }\n"
    ".visible .entry maxk() .maxntid 8 { ret; }\n";

static void
check_kernel_shape(void)
{
	CUcontext ctx = NULL;
	CUmodule m;
	CUfunction req = NULL, max = NULL;
	cuda_ptx_info info;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_ptx_scan(shape_ptx, sizeof(shape_ptx) - 1, &info), 0);
	CHECK_EQ(info.entries[0].static_shared, 65536);
	CHECK_EQ(info.entries[1].static_shared, 65536);
	CHECK(info.entries[0].have_req && !info.entries[1].have_req);
	CHECK_EQ(info.entries[0].req_block[0], 64);
	CHECK_EQ(info.entries[0].req_block[1], 2);
	CHECK_EQ(info.entries[0].req_block[2], 1);
	cuda_ptx_free(&info);
	m = load(shape_ptx);
	CHECK_EQ(cuModuleGetFunction(&req, m, "reqk"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&max, m, "maxk"), CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 64, 2, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* fewer threads is not the shape */
	CHECK(strstr(cudaNativeFailureReason(), ".reqntid is 64, 2, 1") != NULL);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 16, 8, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* the same count, another shape */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 8, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 9, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "block has 9 threads") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "allows 8") != NULL);
	/* the module's 64 KiB plus the dynamic memory is over the device's */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 40000, NULL, NULL, NULL),
	    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	CHECK(strstr(cudaNativeFailureReason(), "105536 bytes") != NULL);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 30000, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A provider with no launch backend refuses a module and a launch. */
static void
check_no_backend(void)
{
	CUcontext ctx = NULL;
	CUmodule m = NULL;
	CUfunction f = NULL;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(cuModuleLoadData(&m, vecadd_ptx), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "cannot run kernels") != NULL);
	cuda_module_test_no_launch(0);
	m = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&f, m, "noargs"), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	cuda_module_test_no_launch(0);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* The helper directory is flat: its files, then it. */
static void
remove_helpers(void)
{
	char path[1100];
	struct dirent *e;
	DIR *d = opendir(helper_dir);

	while (d != NULL && (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		snprintf(path, sizeof(path), "%s/%s", helper_dir, e->d_name);
		unlink(path);
	}
	if (d != NULL)
		closedir(d);
	rmdir(helper_dir);
}

int
main(int argc, char **argv)
{
	const char *tmp = getenv("TMPDIR");

	if (argc < 2) {
		fprintf(stderr, "usage: launch_test preinit|main\n");
		return (2);
	}
	if (strcmp(argv[1], "preinit") == 0) {
		check_preinit();
		return (t_done("launch_test preinit"));
	}
	if (tmp == NULL || *tmp != '/') {
		fprintf(stderr, "launch_test: TMPDIR must be absolute\n");
		return (2);
	}
	snprintf(helper_dir, sizeof(helper_dir), "%s/launch-test.XXXXXX", tmp);
	if (mkdtemp(helper_dir) == NULL) {
		perror("mkdtemp");
		return (2);
	}
	check_names_and_errors();
	check_scan();
	check_scan_refusals();
	check_code_parse();
	check_compiler();
	check_nvrm_launch();
	check_module_api();
	check_no_backend();
	check_launch_in_flight();
	check_kernel_shape();
	remove_helpers();
	return (t_done("launch_test"));
}
