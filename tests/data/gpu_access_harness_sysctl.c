/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_sysctl.c - the sysctls: the state written by the
 * superuser, the refusals, the big bytes, the format and the atomic slots.
 */
/* scenario_sysctl - the state is written by the superuser only, and a
 * read that does not fit says so. */
static void
scenario_sysctl(void)
{
	char buf[1024];

	/* the three variables that are written are marked as writable */
	CHECK((sysctl_flags("gpu_access_jails") & CTLFLAG_RW) != 0,
	    "the jail grants are read-write");
	CHECK((sysctl_flags("gpu_wired_limit") & CTLFLAG_RW) != 0,
	    "the limit of one user is read-write");
	CHECK((sysctl_flags("gpu_wired_total_limit") & CTLFLAG_RW) != 0,
	    "the limit of the host is read-write");
	CHECK((sysctl_flags("gpu_access") & CTLFLAG_RW) == 0,
	    "the state of the check is read-only");
	CHECK((sysctl_flags("gpu_wired_bytes") & CTLFLAG_RW) == 0,
	    "the total of the wired memory is read-only");

	/* a user that may open a node may not change the rules */
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(sysctl_write_string("gpu_access_jails", "3:all") == EPERM,
	    "a user that is not the superuser may not set the jail grants");
	CHECK(sysctl_write_int("gpu_wired_limit", 1024) == EPERM,
	    "a user that is not the superuser may not set the limit of one user");
	CHECK(sysctl_write_int("gpu_wired_total_limit", 1024) == EPERM,
	    "a user that is not the superuser may not set the limit of the host");
	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0 &&
	    strcmp(buf, "") == 0, "the grants are the ones that were there (%s)", buf);
	CHECK(sysctl_read_int("gpu_wired_limit", 8) == 0,
	    "the limit of one user is the one that was there (%lld)",
	    (long long)sysctl_read_int("gpu_wired_limit", 8));

	/* the superuser may */
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", "3:0") == 0,
	    "the superuser may set the jail grants");
	CHECK(sysctl_write_int("gpu_wired_limit", 1024) == 0,
	    "the superuser may set the limit of one user");

	/*
	 * A read whose buffer is too small must say that the value did not
	 * fit: a handler that says nothing tells the caller that it got the
	 * whole value.
	 */
	CHECK(sysctl_read_int_short("gpu_wired_bytes", 1) != 0,
	    "a read into a buffer that is too small fails");
	CHECK(sysctl_read_int_short("gpu_access", 1) != 0,
	    "a read of a small value into a buffer that is too small fails");
	CHECK(sysctl_read_int_short("gpu_wired_bytes", 8) == 0,
	    "a read into a buffer that fits succeeds");
}

/*
 * scenario_refusals - the client sees only "no memory", so the reason is
 * written to the log, and the reasons are told apart.
 */
static void
scenario_refusals(void)
{
	char msg[512];

	/* a limit of one user refuses the allocation */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	nvga_fake_log[0] = '\0';
	nvga_fake_log_calls = 0;
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x7000) == ENOMEM,
	    "the allocation over the limit is refused");
	CHECK(nvga_fake_log_calls == 1, "the refusal was written to the log (%d)",
	    nvga_fake_log_calls);
	snprintf(msg, sizeof(msg), "%s", nvga_fake_log);
	CHECK(strstr(msg, "the limit of one user") != NULL,
	    "the log says which limit refused it (%s)", msg);

	/* the limit of the host refuses the allocation */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 0) == 0, "the limit of one user is taken away");
	CHECK(sysctl_write_int("gpu_wired_total_limit", 1024 * 1024) == 0, "the host limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	nvga_fake_log[0] = '\0';
	nvga_fake_log_calls = 0;
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x7100) == ENOMEM,
	    "the allocation over the limit of the host is refused");
	snprintf(msg, sizeof(msg), "%s", nvga_fake_log);
	CHECK(strstr(msg, "the limit of the whole host") != NULL,
	    "the log says which limit refused it (%s)", msg);

	/* the table of the totals is full: another reason altogether */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_total_limit", 0) == 0, "the host limit is taken away");
	nvga_fake_log[0] = '\0';
	nvga_fake_log_calls = 0;
	CHECK(nvga_wired_alloc(UINT64_MAX, 2, (void *)0x7200) == ENOMEM,
	    "the allocation whose size does not fit is refused");
	snprintf(msg, sizeof(msg), "%s", nvga_fake_log);
	CHECK(strstr(msg, "the size of the request does not fit") != NULL,
	    "the log says the size does not fit (%s)", msg);
	CHECK(strstr(msg, "the limit of one user") == NULL,
	    "the reason of the refusal is not the limit (%s)", msg);

	/* the log names the caller, and not root, and not a sentinel */
	nvga_fake_thread.td_ucred = &cred_jail;
	nvga_fake_log[0] = '\0';
	CHECK(nvga_wired_alloc(UINT64_MAX, 2, (void *)0x7300) == ENOMEM,
	    "the size that does not fit is refused for the jail too");
	snprintf(msg, sizeof(msg), "%s", nvga_fake_log);
	CHECK(strstr(msg, "uid 1002 (jail 3)") != NULL,
	    "the log names the caller and the jail (%s)", msg);
	CHECK(strstr(msg, "uid 0") == NULL && strstr(msg, "jail -1") == NULL,
	    "the log blames neither root nor a sentinel (%s)", msg);
	CHECK(msg[strlen(msg) - 1] == '\n', "the log line ends the line");
	CHECK(nvga_fake_log_level == LOG_NOTICE, "the log level is a named one (%d)",
	    nvga_fake_log_level);
	nvga_fake_thread.td_ucred = &cred_group;
	nvga_fake_log[0] = '\0';
	CHECK(nvga_wired_alloc(UINT64_MAX, 2, (void *)0x7400) == ENOMEM, "refused");
	CHECK(strstr(nvga_fake_log, "(no jail)") != NULL,
	    "a caller outside a jail is named so (%s)", nvga_fake_log);

	/* the reasons name the knob that holds the request */
	as_root();
	CHECK(sysctl_write_int("gpu_wired_limit", 1024 * 1024) == 0, "the limit is set");
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x7500) == ENOMEM, "refused over the limit");
	CHECK(strstr(nvga_fake_log, "hw.nvidia.gpu_wired_limit") != NULL,
	    "the log names the knob (%s)", nvga_fake_log);

	/* a client that loops is counted every time and logged at the rate */
	nvga_fake_ratelimit = 1;
	nvga_fake_log[0] = '\0';
	nvga_fake_log_calls = 0;
	CHECK(nvga_wired_alloc(2048, 1024, (void *)0x7600) == ENOMEM, "refused again");
	CHECK(nvga_fake_log_calls == 0, "the rate limit holds the log (%d)", nvga_fake_log_calls);
	CHECK(sysctl_read_int("gpu_wired_refused", 8) >= 5,
	    "the refusals are all counted (%lld)",
	    (long long)sysctl_read_int("gpu_wired_refused", 8));
	nvga_fake_ratelimit = 0;
}

/*
 * scenario_bigbytes - the byte count is not cut at 2 GiB.  The wired memory
 * of the GPU is larger than that on a board with this much RAM, so a count
 * that fits in 32 bits would show the wrong number.
 */
static void
scenario_bigbytes(void)
{
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(nvga_wired_alloc(3 * 1024 * 1024, 1024, (void *)0xd000) == 0,
	    "a charge of more than 2 GiB is taken");
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 3LL * 1024 * 1024 * 1024,
	    "the byte count holds more than 2 GiB (%lld)",
	    (long long)sysctl_read_int("gpu_wired_bytes", 8));
	nvga_wired_free((void *)0xd000);
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "the big charge comes back");
}

/*
 * scenario_format - the two string sysctls must hand over the whole
 * string they hold.
 *
 * The grants of sixteen jails, each of them every unit, and the list of a
 * hundred users that hold some of the memory of the GPU, are both longer
 * than a page.  A read that cuts the string short would be a lie twice
 * over: the reader would see a grant that is not there, and a read
 * followed by a write would drop the grants that did not fit.  A read that
 * hands over more bytes than the string holds has read past the end of
 * its own buffer, which is worse.
 */
static void
scenario_format(void)
{
	char buf[NVGA_FMT_SIZE + 16];
	char grants[NVGA_GRANTS_SIZE];
	struct ucred c;
	int i, n, off;

	/*
	 * The fit check itself: a buffer that is too small takes nothing,
	 * and nothing is written past the end of it.
	 */
	{
		char small[8];
		size_t soff;
		int full = 0;

		memset(small, 'x', sizeof(small));
		soff = nvga_fmt_add(small, sizeof(small), 0, &full, "abc");
		CHECK(soff == 3 && !full, "the text that fits is added");
		soff = nvga_fmt_add(small, sizeof(small), soff, &full, "de");
		CHECK(soff == 5 && !full, "the text that fits is added too");
		soff = nvga_fmt_add(small, sizeof(small), soff, &full, "fghi");
		CHECK(full == 1 && soff == 5,
		    "the text that does not fit is not added (%d, %zu)", full, soff);
		CHECK(strcmp(small, "abcde") == 0, "the string is whole (%s)", small);
		CHECK(small[6] == 'x' && small[7] == 'x',
		    "nothing was written past the end of the buffer");
	}

	/*
	 * The buffer of the string sysctls is derived from the longest
	 * string they can hold: a buffer that is too small would cut the
	 * list of the totals short and hide the last entries.
	 */
	CHECK(NVGA_FMT_SIZE >= NVGA_GRANTS_SIZE && NVGA_FMT_SIZE >= NVGA_TOTALS_SIZE,
	    "the buffer holds the longer of the two lists (%d)", NVGA_FMT_SIZE);

	/* the worst case: every jail holds every unit, written out in full */
	off = 0;
	grants[0] = '\0';
	for (i = 1; i <= NVGA_MAX_JAILS; i++) {
		int u;

		n = snprintf(grants + off, sizeof(grants) - (size_t)off,
		    "%s%d:", i > 1 ? ";" : "", i);
		off += n;
		for (u = 0; u < NVGA_MAX_UNITS; u++) {
			n = snprintf(grants + off, sizeof(grants) - (size_t)off,
			    "%s%d", u > 0 ? "," : "", u);
			CHECK(n > 0 && (size_t)n < sizeof(grants) - (size_t)off,
			    "the unit %d of jail %d is built", u, i);
			if (n <= 0)
				break;
			off += n;
		}
	}
	as_root();
	CHECK(sysctl_write_string("gpu_access_jails", grants) == 0,
	    "the grants of every jail are accepted");

	CHECK(sysctl_read_string("gpu_access_jails", buf, sizeof(buf)) == 0,
	    "the grants are read");
	CHECK(nvga_fake_out_len == strlen(buf) + 1,
	    "the read handed over exactly the string (%zu bytes, %zu in it)",
	    nvga_fake_out_len, strlen(buf) + 1);
	CHECK(strlen(buf) > 1024,
	    "the whole form of the grants came back (%zu bytes)", strlen(buf));
	CHECK(strcmp(buf, grants) == 0,
	    "the worst case of the grants came back whole (%zu of %zu bytes)",
	    strlen(buf), strlen(grants));
	CHECK(strlen(grants) < (size_t)NVGA_GRANTS_SIZE,
	    "the worst case fits the size derived for it (%zu < %d)",
	    strlen(grants), NVGA_GRANTS_SIZE);

	/* many users hold some of the memory of the GPU */
	for (i = 0; i < 100; i++) {
		memset(&c, 0, sizeof(c));
		c.cr_uid = 2000 + i;
		c.cr_ruid = 2000 + i;
		nvga_fake_thread.td_ucred = &c;
		CHECK(nvga_wired_alloc(1, 4096,
		    (void *)(uintptr_t)(0x10000 + i)) == 0,
		    "the allocation of user %d is charged", 2000 + i);
	}
	nvga_fake_thread.td_ucred = &cred_group;
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0,
	    "the list of the users is read");
	CHECK(nvga_fake_out_len == strlen(buf) + 1,
	    "the read handed over exactly the list (%zu bytes, %zu in it)",
	    nvga_fake_out_len, strlen(buf) + 1);
	CHECK(strlen(buf) > 1024,
	    "the whole list came back (%zu bytes)", strlen(buf));
}

/*
 * scenario_slots_atomic - a charge that is refused because a table is full
 * leaves nothing behind: a slot made for it in the other table goes back.
 */
static void
scenario_slots_atomic(void)
{
	static struct prison pr[NVGA_UID_SLOTS + 1];
	char buf[NVGA_FMT_SIZE + 16];
	int i;

	/* one uid holds memory in every one of 128 jails: the jail table is full */
	for (i = 0; i < NVGA_UID_SLOTS; i++) {
		pr[i].pr_id = 300 + i;
		memset(&slot_cred, 0, sizeof(slot_cred));
		slot_cred.cr_uid = slot_cred.cr_ruid = 6000;
		slot_cred.cr_prison = &pr[i];
		nvga_fake_thread.td_ucred = &slot_cred;
		CHECK(nvga_wired_alloc(1, 4096, (void *)(uintptr_t)(0x60000 + i)) == 0,
		    "the allocation in jail %d is charged", 300 + i);
	}

	/* a fresh uid in a fresh jail: the jail table is full, and the uid slot goes back */
	pr[NVGA_UID_SLOTS].pr_id = 300 + NVGA_UID_SLOTS;
	memset(&slot_cred, 0, sizeof(slot_cred));
	slot_cred.cr_uid = slot_cred.cr_ruid = 7000;
	slot_cred.cr_prison = &pr[NVGA_UID_SLOTS];
	nvga_fake_thread.td_ucred = &slot_cred;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x6ffff) == ENOMEM,
	    "a fresh jail with the jail table full is refused");
	CHECK(sysctl_read_string("gpu_wired_uids", buf, sizeof(buf)) == 0 &&
	    strstr(buf, "u7000") == NULL,
	    "the refused charge left no slot of its uid behind (%s)", buf);

	/* the uid is not shut out: outside a jail it still has a slot */
	slot_cred.cr_prison = &prison0;
	CHECK(nvga_wired_alloc(1, 4096, (void *)0x6fffe) == 0,
	    "the same uid outside a jail is charged");
	nvga_wired_free((void *)0x6fffe);

	for (i = 0; i < NVGA_UID_SLOTS; i++) {
		pr[i].pr_id = 300 + i;
		memset(&slot_cred, 0, sizeof(slot_cred));
		slot_cred.cr_uid = slot_cred.cr_ruid = 6000;
		slot_cred.cr_prison = &pr[i];
		nvga_fake_thread.td_ucred = &slot_cred;
		nvga_wired_free((void *)(uintptr_t)(0x60000 + i));
	}
	CHECK(sysctl_read_int("gpu_wired_bytes", 8) == 0, "every charge was given back");
}
