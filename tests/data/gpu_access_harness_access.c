/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_access.c - the access the jail and the wired accounting
 */
static void
scenario_access(void)
{
	/* a user in the group may attach a GPU */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "a user in the group may attach a GPU");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == 0, "a user in the group may attach the second GPU");

	/* a user without access may not */
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EACCES, "a user outside the group is refused");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EACCES, "a user outside the group is refused the second GPU too");

	/* the host root may */
	nvga_fake_thread.td_ucred = &cred_root;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the host root may attach a GPU");

	/* a GPU that is not there is refused: no unit, no right to prove */
	CHECK(nvga_check_attach(0xDEAD0000, &own_a) == ENODEV, "a GPU that is not there is refused");

	/* the refusals are counted, and the state shows it */
	CHECK(sysctl_read_int("gpu_access", 4) == 1, "the access check is in force");
	CHECK(sysctl_read_int("gpu_access_group", 4) == GID_VIDEO,
	    "the group that owns the nodes is shown");
	CHECK(sysctl_read_int("gpu_access_denied", 8) == 3,
	    "the refused attaches are counted (%lld)",
	    (long long)sysctl_read_int("gpu_access_denied", 8));
}

static void
scenario_jail(void)
{
	char buf[1024];

	/* a jail is granted nothing by default */
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM, "a jail with no grant is refused");

	/* the grant is set the way the sysctl sets it */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the jail grant is accepted");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the jail may attach the GPU it was granted");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EPERM, "the jail may not attach another GPU");

	/* the grant is shown */
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "3:0") == 0, "the grant in force is shown (%s)", buf);

	/* a malformed grant is refused whole: the grants in force stay */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:x") != 0, "a malformed grant is refused");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the grant in force survives a malformed one");

	/*
	 * A grant without a unit grants nothing: it is refused, so that it
	 * cannot replace a grant that holds.
	 */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:") != 0,
	    "a grant without a unit is refused");
	CHECK(sysctl_write_string("gpu_access_jails", "3:0,") != 0,
	    "a grant with a separator without a second half is refused");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0,
	    "the grant in force survives a grant without a unit");
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "3:0") == 0, "the grant in force is the one that was there (%s)", buf);

	/*
	 * A jail has one grant: a second grant for the same jail would
	 * leave the administrator guessing which of the two is in force.
	 */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0;3:1") != 0,
	    "a second grant for the same jail is refused");

	/* the jailed root is not the host root */
	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM, "the jailed root is not the host root");

	/* a second jail is a second grant */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0;5:1") == 0, "two jail grants are accepted");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the first jail keeps its grant");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EPERM, "the first jail is not granted the second GPU");

	/* a unit named twice in a grant is refused, and the grant in force stays */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the grant is made");
	CHECK(sysctl_write_string("gpu_access_jails", "3:0,0") != 0,
	    "a unit named twice is refused");
	CHECK(sysctl_write_string("gpu_access_jails", "3:1,0,1") != 0,
	    "a unit named twice, apart, is refused");
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "3:0") == 0, "the grant in force stays (%s)", buf);
	CHECK(sysctl_write_string("gpu_access_jails", "3:0,1") == 0,
	    "two different units are accepted");

	/* "all" grants every unit */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "4:all") == 0, "an all grant is accepted");
	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the all grant covers the first GPU");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == 0, "the all grant covers the second GPU");
}

static void
scenario_wired(void)
{
	char buf[1024];

	/* an allocation is charged to the uid */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x1000) == 0, "the first allocation is charged");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 512 * 1024,
	    "the host total holds the charge (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "u1001:524288") != NULL, "the uid total is shown (%s)", buf);
	CHECK(nvga_fake_racct_add_calls == 1, "the kernel's accounting was charged once (%d)",
	    nvga_fake_racct_add_calls);
	CHECK(nvga_fake_racct_uid_bytes == 512 * 1024, "the uid container holds the charge (%llu)",
	    (unsigned long long)nvga_fake_racct_uid_bytes);

	/* a second allocation adds up */
	CHECK(nvga_wired_alloc(256, 1024, (void *)0x2000) == 0, "the second allocation is charged");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 768 * 1024,
	    "the host total holds both charges (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));

	/* a size that does not fit is refused (no limit is in force yet) */
	CHECK(nvga_wired_alloc(UINT64_MAX, 2, (void *)0xb000) == ENOMEM,
	    "an allocation whose size does not fit is refused");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 768 * 1024,
	    "a refused size charges nothing");

	/* over the limit of one credential: refused, and nothing is charged */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x3000) == ENOMEM,
	    "an allocation over the limit is refused");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 768 * 1024,
	    "a refused allocation charges nothing");
	CHECK(nvga_fake_racct_add_calls == 2, "a refused allocation does not charge the kernel (%d)",
	    nvga_fake_racct_add_calls);

	/*
	 * Every allocation that is refused is counted, whatever the reason
	 * is: the size that does not fit and the limit that is over.
	 */
	CHECK(sysctl_read_int("gpu_wired_refused", 8) == 2,
	    "the refused allocations are counted (%lld)",
	    (long long)sysctl_read_int("gpu_wired_refused", 8));

	/* the memory comes back */
	nvga_wired_free((void *)0x1000);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 256 * 1024,
	    "the host total falls when the memory comes back (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));
	CHECK(nvga_fake_racct_sub_calls == 1, "the kernel's accounting was credited back once (%d)",
	    nvga_fake_racct_sub_calls);
	CHECK(nvga_fake_racct_uid_bytes == 256 * 1024, "the uid container holds what is left (%llu)",
	    (unsigned long long)nvga_fake_racct_uid_bytes);

	/* a memory that was never charged changes nothing */
	nvga_wired_free((void *)0x9999);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 256 * 1024, "an uncharged memory changes nothing");
	CHECK(nvga_fake_racct_sub_calls == 1, "an uncharged memory credits nothing back");

	/* the host's own limit */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit of one user is taken away");
	CHECK(sysctl_write_int("gpu_wired_total_limit", 1024 * 1024) == 0, "the host limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(256, 1024, (void *)0x8000) == 0,
	    "an allocation under the host limit is charged");
	CHECK(nvga_wired_alloc(1024, 1024, (void *)0x9000) == ENOMEM,
	    "an allocation over the host limit is refused");

	/* a limit set under the total that is already held */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 0) == 0, "the host limit is taken away");
	CHECK(sysctl_write_int("gpu_wired_limit", 1024) == 0, "a limit under the total is set");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(1, 1024, (void *)0xa000) == ENOMEM,
	    "an allocation is refused when the total already stands over the limit");
	CHECK(sysctl_read_int("gpu_wired_refused", 8) == 4,
	    "every refused allocation is counted (%lld)",
	    (long long)sysctl_read_int("gpu_wired_refused", 8));
}

static void
scenario_wired_jail(void)
{
	char buf[1024];
	struct ucred plain, other;

	/* the charge of a jail is the jail's own */
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_wired_alloc(1024, 1024, (void *)0x4000) == 0, "the jail's allocation is charged");
	CHECK(nvga_fake_racct_jail_bytes == 1024 * 1024, "the jail container holds the charge (%llu)",
	    (unsigned long long)nvga_fake_racct_jail_bytes);
	CHECK(nvga_fake_racct_uid_bytes == 1024 * 1024,
	    "the uid container holds the jail's charge as well (%llu)",
	    (unsigned long long)nvga_fake_racct_uid_bytes);
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "j3:1048576") != NULL, "the jail total is shown (%s)", buf);

	/* the jail's limit is the jail's own */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 2 * 1024 * 1024) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x5000) == ENOMEM,
	    "the jail's allocation over the limit is refused");
	nvga_wired_free((void *)0x4000);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "the jail's charge comes back (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));

	/*
	 * The limit of one user holds inside a jail too: the limit is about
	 * the user, and what the user holds outside the jail is the user's
	 * own memory as well.
	 */
	memset(&plain, 0, sizeof(plain));
	plain.cr_uid = cred_jail.cr_uid;
	plain.cr_ruid = cred_jail.cr_ruid;
	nvga_fake_thread.td_ucred = &plain;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x6000) == 0,
	    "the user's own allocation is charged");
	nvga_fake_thread.td_ucred = &cred_jail;
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 768 * 1024) == 0,
	    "the limit of one user is set");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x7000) == ENOMEM,
	    "the limit of the user holds inside a jail too");
	nvga_wired_free((void *)0x6000);
	/* the charge of the refused allocation, if the rule let it through */
	nvga_wired_free((void *)0x7000);

	/*
	 * The limit of one jail holds as well: two users of one jail may
	 * not hold between them more than the limit, even when neither of
	 * them is over it on its own.
	 */
	memset(&other, 0, sizeof(other));
	other.cr_uid = 1003;
	other.cr_ruid = 1003;
	other.cr_prison = &jail3;
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0,
	    "the limit is set again");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_wired_alloc(600, 1024, (void *)0x8000) == 0,
	    "the first user of the jail is charged");
	nvga_fake_thread.td_ucred = &other;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x9000) == ENOMEM,
	    "the second user of the jail is refused: the jail holds enough");
	nvga_fake_thread.td_ucred = &cred_jail;
	nvga_wired_free((void *)0x8000);
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit is taken away");
}
