/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_extended_cases.h - 1 test cases: extended_mem of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

/* The page kind, the compression, the handle of the object, a CPU mapping
 * at a fixed address and the overmap of a client mapping. */
static void
test_extended_mem(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL;
	nvrm_mem_params p = { sizeof(p), NVRM_MEM_SYSMEM, 0, 0, 64 * 1024, 0, 0 };
	nvrm_cpu_map_params mp = { sizeof(mp) };

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);

	test_extended_mem_page_kind(cl, &p);
	test_extended_mem_compress(cl, &p, &m);
	/* the handle of the object is the one the RM gave it, and the page
	 * kind reported is the layout the object has: the default is the
	 * pitch layout */
	CHECK(info_of(m).handle != 0);
	CHECK_EQ(info_of(m).pte_kind, NVRM_PTE_KIND_PITCH);
	CHECK_EQ(info_of(m).compress_policy, NVRM_COMPRESS_ANY);
	nvrm_mem_free(m);

	test_extended_mem_overmap(cl, &p, &mp);
	test_extended_mem_overmap_refused(cl, &p, &mp, 0);
	test_extended_mem_overmap_refused(cl, &p, &mp, 1);
	test_extended_mem_overmap_backend(cl, &p);
	test_extended_mem_protection(cl, &p, &mp);
	test_extended_mem_fixed_taken(cl, &p, &mp);

	nvrm_client_close(cl);
	down("extended mem");
}

int
main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	nvrm_rm_set_sys(&mem_sys);
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("rm_mem_test"));
}
