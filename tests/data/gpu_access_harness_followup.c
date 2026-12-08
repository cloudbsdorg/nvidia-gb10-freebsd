/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_followup.c - the follow-up scenarios the policy the gate and the fail-closed path
 */
/* ---- the follow-up scenarios (Track #2374, review of d90d55b) ---- */

static int
sysctl_write_int32(const char *name, int32_t value)
{
	return (sysctl_write_raw(name, &value, sizeof(value)));
}

/*
 * The policy, called directly: the wrap guard of the limit test, and the
 * units that are not GPUs.  The glue answers the control device itself, so
 * only a direct call reaches the policy's own rule for it.
 */
static void
scenario_policy(void)
{
	struct nvga_cred plain, root, jailed, member;
	struct nvga_rules rules;
	struct nvga_limits lim;
	uint32_t video = GID_VIDEO;
	int unit;

	/* the limit test, at its edges */
	CHECK(!nvga_over(10, 90, 100), "a request that ends exactly at the limit is not over");
	CHECK(nvga_over(10, 91, 100), "a request one byte past the limit is over");
	CHECK(nvga_over(101, 0, 100), "a total already past the limit is over, whatever is asked");
	CHECK(!nvga_over(UINT64_MAX, UINT64_MAX, 0), "a limit of 0 is no limit");
	/* a sum that wraps: 10 + (2^64 - 6) is 4 as a 64-bit number */
	CHECK(nvga_over(10, UINT64_MAX - 5, 100),
	    "a request whose sum with the total wraps is over the limit");
	CHECK(nvga_over(2, UINT64_MAX - 1, UINT64_MAX),
	    "a sum that wraps to zero is over a limit of UINT64_MAX");
	memset(&lim, 0, sizeof(lim));
	lim.total = 100;
	lim.rctl_available = NVGA_RCTL_NO_RULE;
	CHECK(nvga_wired_refused_by(0, 0, 0, 10, UINT64_MAX - 5, &lim) == NVGA_REFUSE_HOST,
	    "the host limit refuses a request whose sum wraps");
	CHECK(nvga_wired_refused_by(0, 0, 0, 10, 50, &lim) == NVGA_REFUSE_NONE,
	    "the host limit lets a request under it through");

	/* the units: the control device, a GPU, and a device with no unit */
	memset(&rules, 0, sizeof(rules));
	rules.node_gid = GID_VIDEO;
	rules.allow_root = 1;
	memset(&plain, 0, sizeof(plain));
	plain.uid = plain.ruid = plain.egid = 1000;
	plain.jail_id = -1;
	root = plain;
	root.uid = root.ruid = 0;
	member = plain;
	member.groups = &video;
	member.ngroups = 1;
	jailed = plain;
	jailed.jail_id = 3;
	jailed.jail_gen = 7;

	CHECK(nvga_may_use(&plain, NVGA_UNIT_CONTROL, &rules) == NVGA_ALLOW,
	    "a user outside the group may ask about the control device");
	CHECK(nvga_may_use(&jailed, NVGA_UNIT_CONTROL, &rules) == NVGA_ALLOW,
	    "a jail with no grant may ask about the control device");
	CHECK(nvga_may_use(&plain, 0, &rules) == NVGA_DENY_GROUP,
	    "a user outside the group is refused a GPU");
	CHECK(nvga_may_use(&jailed, 0, &rules) == NVGA_DENY_JAIL,
	    "a jail with no grant is refused a GPU");
	for (unit = NVGA_UNIT_UNKNOWN; unit >= -9; unit--) {
		CHECK(nvga_may_use(&plain, unit, &rules) == NVGA_DENY_NO_UNIT,
		    "a device with unit %d is refused to a user outside the group", unit);
		CHECK(nvga_may_use(&member, unit, &rules) == NVGA_DENY_NO_UNIT,
		    "a device with unit %d is refused to a member of the group", unit);
		CHECK(nvga_may_use(&root, unit, &rules) == NVGA_DENY_NO_UNIT,
		    "a device with unit %d is refused to the host root", unit);
		CHECK(nvga_may_use(&jailed, unit, &rules) == NVGA_DENY_NO_UNIT,
		    "a device with unit %d is refused to a jail", unit);
	}

	/* a grant is for one jail of an id: its generation must match */
	rules.njails = 1;
	rules.jails[0].jail_id = 3;
	rules.jails[0].gen = 7;
	rules.jails[0].nunits = 1;
	rules.jails[0].units[0] = 0;
	CHECK(nvga_may_use(&jailed, 0, &rules) == NVGA_ALLOW,
	    "the jail the grant was written for may use the GPU");
	jailed.jail_gen = 8;
	CHECK(nvga_may_use(&jailed, 0, &rules) == NVGA_DENY_JAIL,
	    "another jail with the same id does not get the grant");
	jailed.jail_gen = 0;
	CHECK(nvga_may_use(&jailed, 0, &rules) == NVGA_DENY_JAIL,
	    "a jail no grant was written for does not get it");
	rules.jails[0].gen = 0;
	CHECK(nvga_may_use(&jailed, 0, &rules) == NVGA_DENY_JAIL,
	    "a grant written for no running jail applies to no jail, not even one with no generation");

	/* a string of grants binds none of them to a jail: the caller does that */
	rules.jails[0].gen = 9;
	CHECK(nvga_parse_jails("3:0", &rules) == 0 && rules.njails == 1 &&
	    rules.jails[0].gen == 0,
	    "a grant that was read from text is bound to no jail yet (%llu)",
	    (unsigned long long)rules.jails[0].gen);

	/* the accepted values of the clients limit */
	CHECK(!nvga_clients_limit_valid(0), "0 clients is refused");
	CHECK(nvga_clients_limit_valid(1), "1 client is accepted");
	CHECK(nvga_clients_limit_valid(NVGA_MAX_CLIENTS), "the table's size is accepted");
	CHECK(!nvga_clients_limit_valid(NVGA_MAX_CLIENTS + 1), "one past the table is refused");
	CHECK(!nvga_clients_limit_valid(-1), "a negative number is refused");
	CHECK(!nvga_clients_limit_valid(INT64_MAX), "a huge number is refused");
}

/* the unit the RM's gate asks about: only the control state is the control device */
static void
scenario_gate(void)
{
	CHECK(nvga_gate_unit(1, 0, 0) == NVGA_UNIT_CONTROL, "the control state is the control device");
	CHECK(nvga_gate_unit(1, 1, 3) == NVGA_UNIT_CONTROL, "the control state is the control device, whatever else it holds");
	CHECK(nvga_gate_unit(0, 1, 0) == 0, "GPU 0 is unit 0");
	CHECK(nvga_gate_unit(0, 1, 7) == 7, "GPU 7 is unit 7");
	CHECK(nvga_gate_unit(0, 0, 0) == NVGA_UNIT_UNKNOWN, "a state with no device is unknown");
	CHECK(nvga_gate_unit(0, 0, 3) == NVGA_UNIT_UNKNOWN, "a state with no device is unknown, whatever unit it names");
	/* the kernel's own "no unit" is -1, the number of the control device */
	CHECK(nvga_gate_unit(0, 1, -1) == NVGA_UNIT_UNKNOWN,
	    "a device with no unit (-1) is not taken for the control device");
	CHECK(nvga_gate_unit(0, 1, -2) == NVGA_UNIT_UNKNOWN, "any negative raw unit is unknown");
	CHECK(nvga_gate_unit(0, 1, INT32_MIN) == NVGA_UNIT_UNKNOWN, "the lowest raw unit is unknown");

	/* and what the gate then answers, through the policy, for each kind of caller */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_may_use_unit(nvga_gate_unit(1, 0, 0)) == NVGA_ALLOW, "the control state is allowed");
	CHECK(nvga_may_use_unit(nvga_gate_unit(0, 1, -1)) != NVGA_ALLOW,
	    "a device with no unit is refused to a user in the group");
	nvga_fake_thread.td_ucred = &cred_root;
	CHECK(nvga_may_use_unit(nvga_gate_unit(0, 1, -1)) != NVGA_ALLOW,
	    "a device with no unit is refused to the host root");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_may_use_unit(nvga_gate_unit(0, 0, 0)) != NVGA_ALLOW,
	    "a state with no device is refused to a jail");
}

/* the gate fails closed for a device whose unit is not known */
static void
scenario_failclosed(void)
{
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "a client holds GPU 0");
	CHECK(nvga_may_use_unit(NVGA_UNIT_CONTROL) == NVGA_ALLOW, "the control device is allowed");
	CHECK(nvga_may_use_unit(NVGA_UNIT_UNKNOWN) != NVGA_ALLOW,
	    "a device with no unit is refused to a user in the group");
	nvga_fake_thread.td_ucred = &cred_root;
	CHECK(nvga_may_use_unit(NVGA_UNIT_UNKNOWN) != NVGA_ALLOW,
	    "a device with no unit is refused to the host root");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_may_use_unit(NVGA_UNIT_UNKNOWN) != NVGA_ALLOW,
	    "a device with no unit is refused to a jail");
	CHECK(rm_asks(NVGA_UNIT_UNKNOWN) != NVGA_ALLOW,
	    "a device with no unit is refused to the RM's own thread, clients or not");
	CHECK(rm_asks(0) == NVGA_ALLOW, "the GPU the client holds is still answered for it");
	nvga_client_forget(0xC1D00000, &own_a);
	assert_nothing_left("fail closed");
}
