/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_slots.c - the kernel thread, the slots and the identity
 */
/* scenario_kernel - a thread of the kernel has no credential.
 *
 * The driver's own work is charged to the system, but it is not a right
 * to use a GPU: the check fails closed.
 */
static void
scenario_kernel(void)
{
	/* a thread of the kernel has no credential: it may not attach */
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == EPERM,
	    "a thread of the kernel may not attach a GPU");
	CHECK(nvga_may_use_unit(0) == NVGA_DENY_NOCRED,
	    "the RM's question without a client is refused");

	/* the driver's own memory is charged to the system */
	CHECK(nvga_wired_alloc(64, 1024, (void *)0xc000) == 0, "the driver's own memory is charged");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 64 * 1024,
	    "the system's charge is held (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));
	CHECK(nvga_fake_racct_add_calls == 0,
	    "a charge with no credential does not touch the kernel's containers");
	nvga_wired_free((void *)0xc000);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "the system's charge comes back");

	/* a user's limit does not hold the driver's own work */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024) == 0, "a limit is set");
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_wired_alloc(64, 1024, (void *)0xc100) == 0,
	    "the driver's own memory is not held by a user's limit");
	nvga_wired_free((void *)0xc100);
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit is taken away");

	/* but the host's own limit does */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 1024) == 0,
	    "the host limit is set");
	nvga_fake_thread.td_ucred = NULL;
	CHECK(nvga_wired_alloc(64, 1024, (void *)0xc200) == ENOMEM,
	    "the driver's own memory is held by the host's limit");
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 0) == 0, "the host limit is taken away");
}

/*
 * scenario_slots - the table of the totals must not fill up.
 *
 * A uid that holds nothing gives its slot back, and a refused allocation
 * leaves no slot behind: a table of 128 slots must still hold the 129th
 * uid after 128 uids have had memory and given it back.
 *
 * The credential is a static one: the driver keeps a reference to it as
 * long as the charge lives, and a credential that is gone would leave the
 * release reading memory that is not there.
 */
static struct ucred slot_cred;
static struct prison slot_prison[NVGA_UID_SLOTS + 1];

static void
scenario_slots(void)
{
	char buf[16384];
	int i;

	/* 128 uids hold some of the memory of the GPU */
	for (i = 0; i < NVGA_UID_SLOTS; i++) {
		memset(&slot_cred, 0, sizeof(slot_cred));
		slot_cred.cr_uid = 5000 + i;
		slot_cred.cr_ruid = slot_cred.cr_uid;
		nvga_fake_thread.td_ucred = &slot_cred;
		CHECK(nvga_wired_alloc(1, 4096, (void *)(uintptr_t)(0x40000 + i)) == 0,
		    "the allocation of user %d is charged", 5000 + i);
	}

	/* the table is full: the next uid is refused */
	memset(&slot_cred, 0, sizeof(slot_cred));
	slot_cred.cr_uid = 5999;
	slot_cred.cr_ruid = slot_cred.cr_uid;
	nvga_fake_thread.td_ucred = &slot_cred;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x4ffff) == ENOMEM,
	    "an allocation with the table of the totals full is refused");

	/* every one of them gives the memory back */
	for (i = 0; i < NVGA_UID_SLOTS; i++) {
		memset(&slot_cred, 0, sizeof(slot_cred));
		slot_cred.cr_uid = 5000 + i;
		slot_cred.cr_ruid = slot_cred.cr_uid;
		nvga_fake_thread.td_ucred = &slot_cred;
		nvga_wired_free((void *)(uintptr_t)(0x40000 + i));
	}
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0,
	    "the host total is empty again (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));

	/* the 129th uid may hold memory: the slots were given back */
	memset(&slot_cred, 0, sizeof(slot_cred));
	slot_cred.cr_uid = 5999;
	slot_cred.cr_ruid = slot_cred.cr_uid;
	nvga_fake_thread.td_ucred = &slot_cred;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x4ffff) == 0,
	    "the uid after the full table may hold memory");
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "u5999:4096") != NULL,
	    "the uid after the full table is in the list (%s)", buf);
	nvga_wired_free((void *)0x4ffff);

	/*
	 * The same for the jails: a jail id that is used once does not take
	 * a slot for good.
	 */
	for (i = 0; i < NVGA_UID_SLOTS; i++) {
		memset(&slot_prison[i], 0, sizeof(slot_prison[i]));
		slot_prison[i].pr_id = 100 + i;
		memset(&slot_cred, 0, sizeof(slot_cred));
		slot_cred.cr_uid = 6000 + i;
		slot_cred.cr_ruid = slot_cred.cr_uid;
		slot_cred.cr_prison = &slot_prison[i];
		nvga_fake_thread.td_ucred = &slot_cred;
		CHECK(nvga_wired_alloc(1, 4096, (void *)(uintptr_t)(0x50000 + i)) == 0,
		    "the allocation in jail %d is charged", 100 + i);
		nvga_wired_free((void *)(uintptr_t)(0x50000 + i));
	}
	memset(&slot_prison[NVGA_UID_SLOTS], 0, sizeof(slot_prison[NVGA_UID_SLOTS]));
	slot_prison[NVGA_UID_SLOTS].pr_id = 100 + NVGA_UID_SLOTS;
	memset(&slot_cred, 0, sizeof(slot_cred));
	slot_cred.cr_uid = 6999;
	slot_cred.cr_ruid = slot_cred.cr_uid;
	slot_cred.cr_prison = &slot_prison[NVGA_UID_SLOTS];
	nvga_fake_thread.td_ucred = &slot_cred;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x5ffff) == 0,
	    "the jail after the full table may hold memory");

	/* the list of the totals holds every one of them */
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0,
	    "the list of the totals is read");
	CHECK(strstr(buf, "u6999:4096") != NULL, "the uid is in the list (%s)", buf);
	CHECK(strstr(buf, "j228:4096") != NULL, "the jail is in the list (%s)", buf);
}

/*
 * scenario_identity - one identity answers every question.
 *
 * The access decision, the uid bucket and the limit are all about the
 * effective uid: a helper that drops to another uid is not charged to the
 * uid it came from.
 */
static void
scenario_identity(void)
{
	static struct ucred c;
	char buf[1024];

	/*
	 * A process whose real uid is 1002 and whose effective uid is the
	 * root.  The access follows the effective uid (the root may attach),
	 * the accounting follows the real uid, because that is the container
	 * the kernel's own accounting charges: the bucket of the driver and
	 * the rule of rctl(8) name one subject.
	 */
	memset(&c, 0, sizeof(c));
	c.cr_uid = 0;			/* the effective uid */
	c.cr_ruid = 1002;		/* the real uid */
	c.cr_gid = 0;
	c.cr_prison = &prison0;

	nvga_fake_thread.td_ucred = &c;
	CHECK(nvga_check_attach(0xC1D00000, &own_a) == 0,
	    "the access follows the effective uid");
	nvga_client_forget(0xC1D00000, &own_a);
	CHECK(nvga_wired_alloc(512, 1024, (void *)0x6000) == 0,
	    "the allocation of a helper is charged");
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "u1002:524288") != NULL,
	    "the charge is in the bucket of the real uid (%s)", buf);
	CHECK(strstr(buf, "u0:") == NULL,
	    "the charge is not in the bucket of the effective uid (%s)", buf);
	CHECK(nvga_fake_racct_last_ruid == 1002,
	    "the kernel's accounting was charged the same uid (%u)",
	    (unsigned)nvga_fake_racct_last_ruid);

	/* the limit of the real uid holds the helper */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &c;
	CHECK(nvga_wired_alloc(1024, 1024, (void *)0x6100) == ENOMEM,
	    "the limit of the real uid holds the helper");
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit is taken away");
}
