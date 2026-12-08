/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_adversarial.c - the RM threads and the adversarial
 * scenarios.
 *
 * The adversarial scenarios (testing-standard rules 17 to 20): a caller
 * that is not allowed, a caller that holds something stale, and a caller
 * that races another one.  Every case ends with a clear refusal and with
 * nothing left behind: no client credential kept, no charge, no lock held.
 *
 * The harness runs one thread: the races are written as the orders in
 * which two callers' calls can arrive, each order a case of its own.
 */
/* the RM asks from its own thread: no credential, and not a user */
static int
rm_asks(int unit)
{
	struct ucred *saved = nvga_fake_thread.td_ucred;
	int r;

	nvga_fake_thread.td_ucred = NULL;
	r = nvga_may_use_unit(unit);
	nvga_fake_thread.td_ucred = saved;
	return (r);
}

/* nothing is left behind: no client on either GPU, no charge, no lock */
static void
assert_nothing_left(const char *where)
{
	CHECK(rm_asks(0) == NVGA_DENY_NOCRED, "%s: GPU 0 has no client left", where);
	CHECK(rm_asks(1) == NVGA_DENY_NOCRED, "%s: GPU 1 has no client left", where);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "%s: no charge is left (%lld)",
	    where, (long long)sysctl_read_int("gpu_wired_bytes", 8));
	CHECK(nvga_fake_mtx_held == 0, "%s: no lock is held (%d)", where, nvga_fake_mtx_held);
	CHECK(nvga_fake_malloc_under_lock == 0, "%s: nothing was allocated under the lock", where);
	CHECK(nvga_fake_mtx_unmade == 0, "%s: no lock was used unmade (%d)", where,
	    nvga_fake_mtx_unmade);
	CHECK(cred_plain.refs == 0 && cred_group.refs == 0 && cred_jail.refs == 0 &&
	    cred_jailroot.refs == 0 && cred_root.refs == 0,
	    "%s: no credential reference is left (%d %d %d %d %d)", where,
	    cred_plain.refs, cred_group.refs, cred_jail.refs, cred_jailroot.refs,
	    cred_root.refs);
}

/* a foreign user: not in the group, not the root, not the owner of anything */
static void
adv_foreign_user(void)
{
	char buf[256];

	/* the control device is not a GPU: every kind of caller may ask about it */
	CHECK(nvga_may_use_unit(-1) == NVGA_ALLOW, "a user may ask about the control device");
	CHECK(rm_asks(-1) == NVGA_ALLOW, "the RM's own thread may ask about the control device");
	nvga_fake_proc.p_flag = P_SYSTEM;
	nvga_fake_thread.td_ucred = &cred_root;
	CHECK(nvga_may_use_unit(-1) == NVGA_ALLOW, "a system thread may ask about the control device");
	nvga_fake_proc.p_flag = 0;

	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EACCES, "a foreign user is refused GPU 0");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EACCES, "a foreign user is refused GPU 1");
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_GROUP, "the RM gate refuses the foreign user");

	/* it cannot hand itself a grant, nor lift a limit */
	CHECK(sysctl_write_string("gpu_access_jails", "0:all") == EPERM,
	    "a foreign user cannot write a grant");
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == EPERM,
	    "a foreign user cannot lift the limit");
	as_root();
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 && buf[0] == '\0',
	    "the refused writes changed no grant (%s)", buf);
	assert_nothing_left("foreign user");
}

/* a foreign jail: one that was not granted, and one that was granted another GPU */
static void
adv_foreign_jail(void)
{
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "jail 3 is granted GPU 0");

	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM, "a jail with no grant is refused GPU 0");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EPERM, "a jail with no grant is refused GPU 1");

	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EPERM, "a jail is refused the GPU of another grant");

	/* the jailed root cannot grant its own jail, whatever its uid says */
	nvga_fake_thread.td_ucred = &cred_jailroot;
	CHECK(sysctl_write_string("gpu_access_jails", "3:0;4:all") == EPERM,
	    "the root of a jail cannot write a grant");
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM, "the jail is still refused after its attempt");

	/* the host, outside any jail, is not decided by a jail's grant */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == 0, "a host user in the group is not held by a jail grant");
	nvga_client_forget(0xC1D00001, &own_a);
	assert_nothing_left("foreign jail");
}

/* a stale or forged handle: a GPU id nobody has, or one that was given back */
static void
adv_forged_handle(void)
{
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xDEAD0001, &own_a) == ENODEV, "a forged GPU id is refused");
	CHECK(nvga_check_attach(0, &own_a) == ENODEV, "the zero id is refused");
	CHECK(nvga_check_attach(0xC1D00002, &own_a) == ENODEV, "an id one past the last GPU is refused");

	/* a detach by an owner that never attached takes nothing from anyone */
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the group user attaches GPU 0");
	nvga_client_forget(0xDEAD0001, &own_a);
	nvga_client_forget(0xC1D00001, &own_a);
	nvga_client_forget(0xC1D00000, &own_b);		/* an owner that does not hold it */
	nvga_client_forget(0xC1D00000, NULL);
	CHECK(rm_asks(0) == NVGA_ALLOW, "a forged detach did not take the client of GPU 0");

	/* a stale handle: the GPU was given back, and a second give-back changes nothing */
	nvga_client_forget(0xC1D00000, &own_a);
	nvga_client_forget(0xC1D00000, &own_a);
	nvga_client_forget(0xC1D00000, &own_a);
	CHECK(rm_asks(0) == NVGA_DENY_NOCRED, "after the detach the GPU has no client");

	/* the stale handle is refused, not answered with the old client */
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EACCES, "a stale handle gets no right from the old client");
	assert_nothing_left("forged handle");

	/* the GPU goes away: the id it had is a forged id now */
	nvga_fake_thread.td_ucred = &cred_group;
	dc.softc[1] = NULL;
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == ENODEV, "the id of a GPU that went away is refused");
	dc.softc[1] = &sc1;
}

/* two credentials hold the same GPU, in either order, and one of them goes first */
static void
adv_concurrent(void)
{
	/* the foreign user races the owner: the refusal does not take the owner's client */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the owner attaches");
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_check_attach(0xC1D00000, &own_b) == EACCES, "the foreign user racing it is refused");
	CHECK(rm_asks(0) == NVGA_ALLOW, "the owner keeps the GPU the foreign user raced for");
	nvga_client_forget(0xC1D00000, &own_b);		/* the refused one closes too */
	CHECK(rm_asks(0) == NVGA_ALLOW, "the refused caller's close took nothing from the owner");
	nvga_client_forget(0xC1D00000, &own_a);

	/* order one: the jail attaches first, then the host user; the grant is revoked */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "jail 3 is granted GPU 0");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the jail attaches");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_b) == 0, "the host user attaches the same GPU");
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "") == 0, "the grant is revoked");
	CHECK(rm_asks(0) == NVGA_DENY_JAIL,
	    "the right of the host user does not cover the jail that lost its grant (%d)", rm_asks(0));
	nvga_client_forget(0xC1D00000, &own_b);		/* the host user leaves first */
	CHECK(rm_asks(0) == NVGA_DENY_JAIL, "the jail is still refused after the host user left");
	nvga_client_forget(0xC1D00000, &own_a);
	CHECK(rm_asks(0) == NVGA_DENY_NOCRED, "the last one leaving leaves no client");

	/* order two: the host user attaches first, then the jail; the jail goes first */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "jail 3 is granted GPU 0 again");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the host user attaches");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_b) == 0, "the jail attaches the same GPU");
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "") == 0, "the grant is revoked again");
	nvga_client_forget(0xC1D00000, &own_b);		/* the jail leaves */
	CHECK(rm_asks(0) == NVGA_ALLOW,
	    "the host user is answered for itself once the jail is gone (%d)", rm_asks(0));
	nvga_client_forget(0xC1D00000, &own_a);

	/* both want memory: each is charged to itself, and each gives its own back */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(4, 1024, (void *)0x10) == 0, "the owner is charged");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_wired_alloc(8, 1024, (void *)0x20) == 0, "the jail is charged");
	nvga_wired_free((void *)0x10);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 8 * 1024, "the first free gave back only its own");
	nvga_wired_free((void *)0x20);
	assert_nothing_left("concurrent opens");
}

/* more clients than a GPU holds: the one too many is refused and nothing is leaked */
static void
adv_crowd(void)
{
	static int owners[NVGA_MAX_CLIENTS + 1];
	int i;

	nvga_fake_thread.td_ucred = &cred_group;
	for (i = 0; i < NVGA_MAX_CLIENTS; i++)
		CHECK(nvga_check_attach(0xC1D00000, &owners[i]) == 0, "client %d attaches", i);
	CHECK(nvga_check_attach(0xC1D00000, &owners[NVGA_MAX_CLIENTS]) == EBUSY,
	    "the client one too many is refused");
	CHECK(cred_group.refs == NVGA_MAX_CLIENTS, "the refused one holds no credential (%d)",
	    cred_group.refs);
	nvga_client_forget(0xC1D00000, &owners[3]);
	CHECK(nvga_check_attach(0xC1D00000, &owners[NVGA_MAX_CLIENTS]) == 0,
	    "a place that was given back is taken again");
	for (i = 0; i <= NVGA_MAX_CLIENTS; i++)
		nvga_client_forget(0xC1D00000, &owners[i]);
	assert_nothing_left("crowd");
}

/* a descriptor passed to another credential: the right does not travel with it */
static void
adv_fd_passing(void)
{
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the owner attaches GPU 0");
	CHECK(nvga_wired_alloc(4, 1024, (void *)0x30) == 0, "the owner is charged");

	/* the foreign user now holds the descriptor, and asks from its own thread */
	nvga_fake_thread.td_ucred = &cred_plain;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_GROUP,
	    "the RM gate refuses the credential that received the descriptor");
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == EACCES,
	    "the descriptor does not let its new holder attach another GPU");

	/* a jail that received it is refused the same way */
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_JAIL,
	    "the RM gate refuses a jail that received the descriptor");

	/* the memory stays charged to the credential that took it */
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 4 * 1024, "the charge did not move");
	nvga_fake_thread.td_ucred = &cred_plain;
	nvga_wired_free((void *)0x30);			/* the close of the descriptor */
	nvga_client_forget(0xC1D00000, &own_a);
	assert_nothing_left("fd passing");
	CHECK(nvga_fake_racct_uid_bytes == 0, "the kernel's own charge went back to the owner (%llu)",
	    (unsigned long long)nvga_fake_racct_uid_bytes);
}

/* a thread of the kernel carries the credential of the root: it is not a user */
static void
adv_system_thread(void)
{
	char buf[256];

	/* the RM's own thread, with a credential: root, in a system process */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the owner attaches");
	nvga_fake_thread.td_ucred = &cred_root;
	nvga_fake_proc.p_flag = P_SYSTEM;
	CHECK(nvga_may_use_unit(0) == NVGA_ALLOW, "the RM's question is about the client, and it is allowed");
	CHECK(nvga_may_use_unit(1) == NVGA_DENY_NOCRED,
	    "the RM's question about a GPU with no client is refused although the thread is root");
	CHECK(nvga_check_attach(0xC1D00001, &own_b) == EPERM,
	    "a system thread does not attach a GPU with the right of the root");

	/* the driver's own memory is the host's: it is in no user's total, root's included */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0, "the limit of one user is set");
	nvga_fake_thread.td_ucred = &cred_root;
	nvga_fake_proc.p_flag = P_SYSTEM;
	CHECK(nvga_wired_alloc(1024, 1024, (void *)0x50) == 0, "the driver's own memory is not held by a user's limit");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 1024 * 1024, "the host total holds it");
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 && strstr(buf, "u0:") == NULL,
	    "no user's total holds it (%s)", buf);
	nvga_fake_proc.p_flag = 0;
	nvga_fake_thread.td_ucred = &cred_root;
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x51) == 0, "the root, as a user, still has its own limit free");
	nvga_wired_free((void *)0x51);
	nvga_fake_proc.p_flag = P_SYSTEM;
	nvga_wired_free((void *)0x50);
	nvga_fake_proc.p_flag = 0;
	nvga_client_forget(0xC1D00000, &own_a);
	assert_nothing_left("system thread");
}

/* the jail is torn down while its process holds a GPU handle and wired memory */
static void
adv_jail_teardown(void)
{
	char buf[256];

	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "jail 3 is granted GPU 0");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the jail attaches");
	CHECK(nvga_wired_alloc(16, 1024, (void *)0x40) == 0, "the jail is charged");

	/* the administrator removes the jail's grant: its handle stops working at once */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "") == 0, "the grant is removed");
	CHECK(rm_asks(0) == NVGA_DENY_JAIL, "the RM gate refuses the jail that lost its grant");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_b) == EPERM, "the jail cannot attach again");

	/* a new jail that is given the id of the dead one gets no grant from the old one */
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 && buf[0] == '\0',
	    "no grant of the dead jail is left (%s)", buf);

	/* the process dies with the jail: the memory and the handle are given back */
	nvga_wired_free((void *)0x40);
	nvga_client_forget(0xC1D00000, &own_a);
	assert_nothing_left("jail teardown");
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 && strstr(buf, "j3") == NULL,
	    "the dead jail has no total left (%s)", buf);

	/* the same, with the handle given back before the memory */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "the grant is made again");
	nvga_fake_thread.td_ucred = &cred_jail;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the jail attaches again");
	CHECK(nvga_wired_alloc(16, 1024, (void *)0x42) == 0, "the jail is charged again");
	nvga_client_forget(0xC1D00000, &own_a);
	nvga_fake_thread.td_ucred = NULL;
	nvga_wired_free((void *)0x42);
	assert_nothing_left("jail teardown, handle first");
}

/* the driver unloads while a client and a charge are still there */
static void
adv_unload(void)
{
	int64_t d0, r0;

	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the owner attaches");
	CHECK(nvga_wired_alloc(4, 1024, (void *)0x60) == 0, "the owner is charged");
	nvga_fake_thread.td_ucred = &cred_plain;
	d0 = sysctl_read_int("gpu_access_denied", 8);
	r0 = sysctl_read_int("gpu_wired_refused", 8);
	CHECK(nvga_check_attach(0xC1D00000, &own_b) == EACCES, "a refused attach is counted");
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024) == 0, "a limit is set");
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0, "a grant is made");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(4, 1024, (void *)0x62) == ENOMEM, "a refused allocation is counted");
	CHECK(sysctl_read_int("gpu_access_denied", 8) == d0 + 1 &&
	    sysctl_read_int("gpu_wired_refused", 8) == r0 + 1,
	    "the counters hold the old load's refusals (%lld %lld)",
	    (long long)sysctl_read_int("gpu_access_denied", 8),
	    (long long)sysctl_read_int("gpu_wired_refused", 8));

	nvga_fini();
	CHECK(cred_group.refs == 0, "the unload gave every credential back (%d)", cred_group.refs);
	CHECK(nvga_fake_racct_uid_bytes == 0, "the unload gave the kernel's charge back (%llu)",
	    (unsigned long long)nvga_fake_racct_uid_bytes);

	/* a call that arrives after the unload is refused and touches no lock */
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM, "an attach after the unload is refused");
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_NOCRED, "the gate after the unload is closed");
	CHECK(nvga_wired_alloc(1, 1024, (void *)0x61) == ENOMEM, "an allocation after the unload is refused");
	nvga_client_forget(0xC1D00000, &own_a);
	nvga_wired_free((void *)0x60);
	CHECK(nvga_fake_mtx_unmade == 0, "no lock was used after it was destroyed (%d)", nvga_fake_mtx_unmade);

	/* the driver loads again with nothing from before */
	nvga_init();
	CHECK(rm_asks(0) == NVGA_DENY_NOCRED, "the new load holds no client of the old one");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "the new load holds no charge of the old one");
	CHECK(sysctl_read_int("gpu_access_denied", 8) == 0 && sysctl_read_int("gpu_wired_refused", 8) == 0,
	    "the new load holds no count of the old one");
	CHECK(sysctl_read_int("gpu_wired_limit", 8) == 0, "the new load holds no limit of the old one");
	{
		char grants[64];

		CHECK(sysctl_read_string("gpu_access_jails", grants, sizeof(grants)) == 0 &&
		    grants[0] == '\0', "the new load holds no grant of the old one (%s)", grants);
		nvga_fake_thread.td_ucred = &cred_jail;
		CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
		    "a jail that had a grant is refused after the reload");
	}
}

/* the same owner attaches twice, and the GPU goes away while it is held */
static void
adv_owner_twice(void)
{
	char msg[256];

	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the owner attaches");
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0, "the same owner attaches the same GPU again");
	nvga_client_forget(0xC1D00000, &own_a);
	CHECK(rm_asks(0) == NVGA_DENY_NOCRED, "one detach gives the GPU back (%d)", rm_asks(0));
	CHECK(cred_group.refs == 0, "no credential is kept (%d)", cred_group.refs);

	/* the GPU is removed while it is held: the detach still finds the record */
	CHECK(nvga_check_attach(0xC1D00001, &own_a) == 0, "the owner attaches GPU 1");
	dc.softc[1] = NULL;
	nvga_client_forget(0xC1D00001, &own_a);
	dc.softc[1] = &sc1;
	CHECK(rm_asks(1) == NVGA_DENY_NOCRED, "the GPU that went away was given back (%d)", rm_asks(1));
	CHECK(cred_group.refs == 0, "no credential is kept for it (%d)", cred_group.refs);
	assert_nothing_left("owner twice");

	/* the crowd says what to do, and the line names the GPU and the number */
	{
		static int owners[NVGA_MAX_CLIENTS + 1];
		int i;

		for (i = 0; i < NVGA_MAX_CLIENTS; i++)
			(void)nvga_check_attach(0xC1D00000, &owners[i]);
		nvga_fake_log[0] = '\0';
		CHECK(nvga_check_attach(0xC1D00000, &owners[NVGA_MAX_CLIENTS]) == EBUSY,
		    "the client one too many is refused");
		snprintf(msg, sizeof(msg), "%s", nvga_fake_log);
		CHECK(strstr(msg, "3251634176") != NULL && strstr(msg, "32 clients") != NULL &&
		    strstr(msg, "close 1 of them and retry") != NULL,
		    "the line names the GPU, the number and the remedy (%s)", msg);
		for (i = 0; i <= NVGA_MAX_CLIENTS; i++)
			nvga_client_forget(0xC1D00000, &owners[i]);
	}
	assert_nothing_left("crowd message");
}

/* a refusal of the driver's own memory is not blamed on root */
static void
adv_system_label(void)
{
	nvga_fake_thread.td_ucred = &cred_root;
	nvga_fake_proc.p_flag = P_SYSTEM;
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 1024 * 1024) == 0, "the host limit is set");
	nvga_fake_thread.td_ucred = &cred_root;
	nvga_fake_proc.p_flag = P_SYSTEM;
	nvga_fake_log[0] = '\0';
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x70) == ENOMEM, "the driver's own memory over the host limit is refused");
	CHECK(strstr(nvga_fake_log, "the driver's own work") != NULL && strstr(nvga_fake_log, "uid") == NULL,
	    "the line says it is the driver's, not a uid (%s)", nvga_fake_log);
	nvga_fake_proc.p_flag = 0;
	nvga_fake_log[0] = '\0';
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x71) == ENOMEM, "the root's memory over the host limit is refused");
	CHECK(strstr(nvga_fake_log, "real uid 0 (no jail)") != NULL,
	    "the line says it is the root's real uid (%s)", nvga_fake_log);
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 0) == 0, "the host limit is taken away");
	assert_nothing_left("system label");
}

/* a case starts from a clean setup: no grant is in force from the case before */
static void
adv_reset(void)
{
	setup();
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "") == 0, "the grants of the case before are gone");
	nvga_fake_thread.td_ucred = &cred_group;
}

static void
scenario_adversarial(void)
{
	static void (*const cases[])(void) = {
		adv_foreign_user, adv_foreign_jail, adv_forged_handle,
		adv_concurrent, adv_crowd, adv_fd_passing, adv_system_thread,
		adv_jail_teardown, adv_owner_twice, adv_system_label, adv_unload,
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		adv_reset();
		cases[i]();
	}
}
