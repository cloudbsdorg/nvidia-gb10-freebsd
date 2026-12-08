/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_clients.c - the descriptor the jail reuse the clients and the table of the scenarios
 */
/* a descriptor does not carry the right: whoever uses it is asked for itself */
static void
scenario_fdpass(void)
{
	char buf[128];

	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the opener attaches GPU 0");
	CHECK(nvga_may_use_unit(0) == NVGA_ALLOW, "the opener is allowed");

	/* the descriptor is passed to a user outside the group */
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_GROUP,
	    "the user the descriptor was passed to is refused where the gate asks");
	/* and to a jail that was not granted the GPU */
	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_JAIL,
	    "the jail the descriptor was passed to is refused where the gate asks");
	/* the RM's own threads are answered for the credential of the opener */
	CHECK(rm_asks(0) == NVGA_ALLOW,
	    "the RM's own question is answered for the credential the client attached with");

	/* what the receiver allocates is charged to the receiver */
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x7100) == 0, "the receiver is charged");
	CHECK(nvga_fake_racct_last_ruid == 1000, "the charge is the receiver's, not the opener's (%u)",
	    (unsigned)nvga_fake_racct_last_ruid);
	as_root();
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "u1000:4096") != NULL && strstr(buf, "u1001") == NULL,
	    "the receiver's uid holds the bytes, the opener's holds none (%s)", buf);
	nvga_wired_free((void *)0x7100);
	nvga_client_forget(0xC1D00000, &own_a);
	assert_nothing_left("passed descriptor");
}

/* a grant belongs to the jail it was written for, not to the id */
static void
scenario_jailreuse(void)
{
	char buf[64];

	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "jail 3 is granted GPU 0");
	CHECK(nvga_fake_prison_holds == 0, "the jail was not kept held (%d)", nvga_fake_prison_holds);
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the granted jail attaches GPU 0");

	/* writing the same grants again does not make the jail another one */
	as_root();
	nvga_fake_osd_set_calls = 0;
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the same grant is written again");
	CHECK(rm_asks(0) == NVGA_ALLOW, "the granted jail still holds its right after a rewrite (%d)", rm_asks(0));
	CHECK(nvga_fake_osd_set_calls == 0,
	    "a rewrite does not give a running jail a new number (%d)", nvga_fake_osd_set_calls);
	nvga_client_forget(0xC1D00000, &own_a);

	/* jail 3 is removed and the id goes to a new jail */
	nvga_fake_jail_destroy(3);
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
	    "a new jail that took the id of a removed one does not inherit its grant");
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_JAIL, "the RM gate refuses the new jail as well");
	as_root();
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "3:0") == 0, "the grant is still listed, for the administrator to see (%s)", buf);

	/* the administrator grants the new jail on purpose */
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the new jail is granted GPU 0");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the new jail attaches once it is granted");
	nvga_client_forget(0xC1D00000, &own_a);

	/* a grant written for a jail that is not running applies to nobody */
	nvga_fake_jail_destroy(3);
	as_root();
	nvga_fake_jail_gone[3] = 1;
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "a grant for a jail that is not running is kept");
	nvga_fake_jail_gone[3] = 0;
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
	    "a jail that starts later with that id gets nothing until the grants are written again");

	/* a jail that is being removed gets no number either */
	as_root();
	nvga_fake_jail_destroy(3);
	nvga_fake_jail_dying[3] = 1;
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "a grant for a jail that is being removed is kept");
	nvga_fake_jail_dying[3] = 0;
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
	    "a jail that was being removed when the grant was written is not granted");
	CHECK(allprison_lock.held == 0, "the list of the jails was let go (%d)", allprison_lock.held);

	/* a jail whose number cannot be kept gets nothing: the grant fails closed */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "4:1") == 0, "a grant for another jail is in force");
	/* jail 3 is running (the fake finds it) but has no number, and one cannot be kept */
	nvga_fake_osd_fail = 1;
	nvga_fake_jail_destroy(3);
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == ENOMEM,
	    "a write whose jail number cannot be kept is refused, not reported as done");
	nvga_fake_osd_fail = 0;
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "4:1") == 0, "the grants in force are the ones that were there (%s)", buf);
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
	    "a jail whose number could not be kept is not granted");
	CHECK(nvga_fake_prison_holds == 0, "every hold on a jail was given back (%d)", nvga_fake_prison_holds);
	assert_nothing_left("jail id reuse");
}

/* the clients one GPU holds: a sysctl with accepted values, strictly checked */
static void
scenario_maxclients(void)
{
	char buf[64];
	static int owners[4];

	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == NVGA_MAX_CLIENTS,
	    "the default is the size of the table (%lld)",
	    (long long)sysctl_read_int("gpu_access_max_clients", 4));
	CHECK(sysctl_read_string("gpu_access_max_clients_values", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "1-32") == 0, "the accepted values are told (%s)", buf);
	CHECK((sysctl_flags("gpu_access_max_clients") & CTLFLAG_RW) != 0, "the limit can be written");
	CHECK((sysctl_flags("gpu_access_max_clients_values") & CTLFLAG_RW) == 0,
	    "the accepted values are read only");

	/* only the host root writes it */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(sysctl_write_int32("gpu_access_max_clients", 1) == EPERM, "a user cannot write the limit");
	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(sysctl_write_int32("gpu_access_max_clients", 1) == EPERM, "the root of a jail cannot write the limit");
	as_root();
	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == NVGA_MAX_CLIENTS, "the refused writes changed nothing");

	/* strict: outside the range, or of the wrong size, is refused and changes nothing */
	CHECK(sysctl_write_int32("gpu_access_max_clients", 0) == EINVAL, "0 is refused");
	CHECK(sysctl_write_int32("gpu_access_max_clients", -1) == EINVAL, "a negative number is refused");
	CHECK(sysctl_write_int32("gpu_access_max_clients", NVGA_MAX_CLIENTS + 1) == EINVAL, "33 is refused");
	CHECK(sysctl_write_int32("gpu_access_max_clients", INT32_MAX) == EINVAL, "a huge number is refused");
	CHECK(sysctl_write_int("gpu_access_max_clients", 2) == EINVAL, "an 8 byte write of a 4 byte value is refused");
	CHECK(sysctl_write_string("gpu_access_max_clients", "") == EINVAL, "an empty write is refused");
	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == NVGA_MAX_CLIENTS,
	    "the refused values changed nothing (%lld)", (long long)sysctl_read_int("gpu_access_max_clients", 4));

	/* a value in the range is taken, and the GPU holds that many clients */
	CHECK(sysctl_write_int32("gpu_access_max_clients", 2) == 0, "2 is accepted");
	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == 2, "the limit reads back");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &owners[0]) == 0, "the first client is held");
	CHECK(nvga_check_attach(0xC1D00000, &owners[1]) == 0, "the second client is held");
	CHECK(nvga_check_attach(0xC1D00000, &owners[2]) == EBUSY, "the third client is refused with EBUSY");
	CHECK(nvga_check_attach(0xC1D00000, &owners[1]) == 0, "a client that holds the GPU asks again without a new slot");
	CHECK(nvga_check_attach(0xC1D00001, &owners[2]) == 0, "the limit is per GPU: GPU 1 still takes a client");
	nvga_client_forget(0xC1D00001, &owners[2]);
	nvga_client_forget(0xC1D00000, &owners[0]);
	CHECK(nvga_check_attach(0xC1D00000, &owners[2]) == 0, "a closed client frees its place");

	/* a lower limit does not detach the ones that are held; it holds the next attach */
	as_root();
	CHECK(sysctl_write_int32("gpu_access_max_clients", 1) == 0, "1 is accepted");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &owners[0]) == EBUSY, "the limit holds the next attach");
	CHECK(rm_asks(0) == NVGA_ALLOW, "the clients already held are still there");
	/* the line says what is true: two are held, the limit is one, two must close */
	CHECK(strstr(nvga_fake_log, "holds 2 clients") != NULL &&
	    strstr(nvga_fake_log, "limit is 1") != NULL &&
	    strstr(nvga_fake_log, "close 2 of them and retry") != NULL,
	    "the line reports the clients held, the limit and how many to close (%s)", nvga_fake_log);
	nvga_client_forget(0xC1D00000, &owners[1]);
	CHECK(nvga_check_attach(0xC1D00000, &owners[0]) == EBUSY,
	    "closing one client is not enough while the count is still at the limit");
	nvga_client_forget(0xC1D00000, &owners[2]);
	CHECK(nvga_check_attach(0xC1D00000, &owners[0]) == 0, "closing enough lets the next attach in");
	nvga_client_forget(0xC1D00000, &owners[0]);
	assert_nothing_left("clients limit");

	/* the limit is part of the driver's state: it goes with the driver */
	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == 1, "the limit is 1 before the unload");
	nvga_fini();
	nvga_init();
	CHECK(sysctl_read_int("gpu_access_max_clients", 4) == NVGA_MAX_CLIENTS,
	    "a reloaded driver starts at the default limit (%lld)",
	    (long long)sysctl_read_int("gpu_access_max_clients", 4));
}

/* the scenarios by name: one table, so main() does not repeat a branch per scenario */
static const struct {
	const char	*name;
	void		(*run)(void);
} scenarios[] = {
	{ "access", scenario_access },
	{ "jail", scenario_jail },
	{ "wired", scenario_wired },
	{ "wired-jail", scenario_wired_jail },
	{ "rctl", scenario_rctl },
	{ "nodes", scenario_nodes },
	{ "kernel", scenario_kernel },
	{ "groups", scenario_groups },
	{ "rmgate", scenario_rmgate },
	{ "slots", scenario_slots },
	{ "slots-atomic", scenario_slots_atomic },
	{ "identity", scenario_identity },
	{ "sysctl", scenario_sysctl },
	{ "refusals", scenario_refusals },
	{ "bigbytes", scenario_bigbytes },
	{ "format", scenario_format },
	{ "adversarial", scenario_adversarial },
	{ "kacct", scenario_kacct },
	{ "policy", scenario_policy },
	{ "failclosed", scenario_failclosed },
	{ "gate", scenario_gate },
	{ "fdpass", scenario_fdpass },
	{ "jailreuse", scenario_jailreuse },
	{ "maxclients", scenario_maxclients },
};
