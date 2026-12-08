/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_nodes.c - the rctl the nodes the groups and the RM gate
 */
static void
scenario_rctl(void)
{
	/* the rctl cap is honoured */
	nvga_fake_racct_limit = 1024 * 1024;
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x6000) == 0, "the first allocation is under the rctl cap");
	CHECK(nvga_wired_alloc(1024, 1024, (void *)0x7000) == ENOMEM,
	    "an allocation over the rctl cap is refused");

	/*
	 * The rule is about the memory the subject holds, and not about the
	 * memory of the GPU alone: a subject that has already locked a
	 * gigabyte of memory is refused the gigabyte it asks for.
	 */
	nvga_fake_racct_limit = 1024 * 1024 * 1024;
	nvga_fake_racct_usage = 900 * 1024 * 1024;
	nvga_fake_racct_uid_bytes = 0;
	CHECK(nvga_wired_alloc(512, 1024 * 1024, (void *)0x7100) == ENOMEM,
	    "an allocation over what the rule leaves is refused");

	/*
	 * A rule of zero is a rule of zero: rctl -r user:foo
	 * memorylocked:deny=0 denies every amount, and it is not read as
	 * "no rule".
	 */
	nvga_fake_racct_limit = 0;
	nvga_fake_racct_usage = 0;
	nvga_fake_racct_uid_bytes = 0;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x7200) == ENOMEM,
	    "a rule of zero refuses every amount");

	/* no rule at all: nothing holds the request back */
	nvga_fake_racct_limit = UINT64_MAX;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x7300) == 0,
	    "an allocation without a rule is allowed");
	nvga_fake_racct_limit = UINT64_MAX;
}

/*
 * scenario_nodes - the nodes are 0660 and owned by the group.
 */
static void
scenario_nodes(void)
{
	/* the nodes are 0660 and owned by the group */
	CHECK(nvga_device_mode() == 0660, "the nodes are 0660 (%o)", (unsigned)nvga_device_mode());
	CHECK(nvga_device_gid() == GID_VIDEO, "the nodes are owned by the video group by default (%u)",
	    (unsigned)nvga_device_gid());
	nvga_fake_gid = 1234;
	CHECK(nvga_device_gid() == 1234, "the tunable moves the group (%u)",
	    (unsigned)nvga_device_gid());
	nvga_fake_gid = -1;
}

/*
 * scenario_groups - the group of the credential is the group the kernel
 * checks the node against: the whole list counts, and the effective gid
 * is never the one that is lost.
 */
static void
scenario_groups(void)
{
	static struct ucred many;
	int i;

	memset(&many, 0, sizeof(many));
	many.cr_uid = 1010;
	many.cr_ruid = 1010;

	/*
	 * A credential with sixteen supplementary groups, none of them the
	 * group of the nodes, whose effective gid is that group: the node's
	 * own permission test lets it open the node, and so must the
	 * driver.
	 */
	many.cr_ngroups = 16;
	for (i = 0; i < 16; i++)
		many.cr_groups[i] = 100 + i;
	many.cr_gid = GID_VIDEO;
	nvga_fake_thread.td_ucred = &many;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0,
	    "a credential whose effective gid is the group of the nodes may attach");

	/*
	 * A credential with seventeen groups, the seventeenth of them the
	 * group of the nodes: the list is not cut short.
	 */
	many.cr_ngroups = 17;
	for (i = 0; i < 17; i++)
		many.cr_groups[i] = 100 + i;
	many.cr_groups[16] = GID_VIDEO;
	many.cr_gid = 1000;
	nvga_fake_thread.td_ucred = &many;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0,
	    "a credential whose seventeenth group is the group of the nodes may attach");

	/* a credential that is in neither is refused */
	many.cr_ngroups = 17;
	for (i = 0; i < 17; i++)
		many.cr_groups[i] = 100 + i;
	many.cr_gid = 1000;
	nvga_fake_thread.td_ucred = &many;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EACCES,
	    "a credential that is in neither is refused");
}

/*
 * scenario_rmgate - the RM's own question.
 *
 * The RM asks whether it may use a GPU from its own threads, where there
 * is no credential of a user behind the question.  The question is then
 * about the client that attached the GPU, and a question without a client
 * is refused.
 */
static void
scenario_rmgate(void)
{
	/* a GPU that no client has attached: the question is refused */
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_NOCRED,
	    "the RM's question about a GPU without a client is refused (%d)",
	    nvga_may_use_unit(0));

	/* the client of the GPU is a jail that was granted the GPU */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the jail grant is accepted");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the jail attaches the GPU it was granted");

	/* the RM asks from its own thread: the answer is about the client */
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_may_use_unit(0) == NVGA_ALLOW,
	    "the RM's question is answered about the client that attached the GPU (%d)",
	    nvga_may_use_unit(0));
	CHECK(nvga_may_use_unit(1) == NVGA_DENY_NOCRED,
	    "the RM's question about the other GPU has no client");

	/* the grant is taken away: the client may not use the GPU any more */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "") == 0, "the grant is taken away");
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_JAIL,
	    "the RM's question is refused when the client lost the grant (%d)",
	    nvga_may_use_unit(0));

	/* the client detaches: the GPU has no client any more */
	nvga_client_forget(0xC1D00000, &own_a);
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_NOCRED,
	    "the RM's question is refused when the client is gone (%d)",
	    nvga_may_use_unit(0));
}
