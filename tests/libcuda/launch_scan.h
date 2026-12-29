/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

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
		{ ".version 8.0\n.target sm_120\n.global .u32 g = bogus;\n",
		    "initializer" },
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
