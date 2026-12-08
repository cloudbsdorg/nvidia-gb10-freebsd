/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_kacct.c - the kernel accounting in a build with and without RACCT
 */
/*
 * scenario_kacct - what the module says about the kernel's accounting, and
 * what it does about it.  The same scenario runs in a build with RACCT (the
 * kernel's accounting is charged and asked) and in a build without it
 * (nothing is charged to the kernel, the sysctl says 0, and the driver's
 * own limits still hold).
 */
int racct_enable = 1;

static void
scenario_kacct(void)
{
	void *h = (void *)0x9100;

	nvga_fake_thread.td_ucred = &cred_group;
#ifdef RACCT
	CHECK(sysctl_read_int("gpu_kernel_accounting", 4) == 1,
	    "a build with RACCT says the kernel's accounting is in use");
	CHECK(nvga_wired_alloc(1, 4096, h) == 0, "an allocation is charged");
	CHECK(nvga_fake_racct_add_calls == 1,
	    "the kernel's container is charged once (%d)",
	    nvga_fake_racct_add_calls);
	nvga_wired_free(h);
	CHECK(nvga_fake_racct_sub_calls == 1,
	    "the kernel's container is credited once (%d)",
	    nvga_fake_racct_sub_calls);
	/* compiled in but switched off (kern.racct.enable=0): says 0 */
	racct_enable = 0;
	CHECK(sysctl_read_int("gpu_kernel_accounting", 4) == 0,
	    "RACCT compiled in but disabled at run time reports 0");
	racct_enable = 1;
#else
	CHECK(sysctl_read_int("gpu_kernel_accounting", 4) == 0,
	    "a build without RACCT says the kernel's accounting is unavailable");
	/* a rule that would deny every amount is not there to be asked */
	nvga_fake_racct_limit = 0;
	CHECK(nvga_wired_alloc(1, 4096, h) == 0,
	    "no rctl rule is applied in a build without RACCT");
	CHECK(nvga_fake_racct_add_calls == 0,
	    "the kernel's container is not charged (%d)",
	    nvga_fake_racct_add_calls);
	nvga_wired_free(h);
	CHECK(nvga_fake_racct_sub_calls == 0,
	    "the kernel's container is not credited (%d)",
	    nvga_fake_racct_sub_calls);
	/* the driver's own limit still holds */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 8192) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x9200) == 0,
	    "the first allocation is under the driver's limit");
	CHECK(nvga_wired_alloc(1, 8192, (void *)0x9300) == ENOMEM,
	    "an allocation over the driver's own limit is refused");
	nvga_wired_free((void *)0x9200);
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit is taken away");
#endif
}
