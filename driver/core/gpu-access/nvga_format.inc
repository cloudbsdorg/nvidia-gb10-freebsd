/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_format.inc - the string forms of the grants and the read-write sysctls that show them
 *
 * Part of nvga_glue.c: it is included there, inside the one translation
 * unit, so the state stays static and the module exports the same symbols.
 */

/*
 * nvga_jails_format - the jail grants in the string form the sysctl shows.
 */
static int
nvga_jails_format(char *buf, size_t len)
{
	struct nvga_jail_grant *g;
	char tmp[32];
	size_t off = 0;
	int j, u, n, full = 0;

	if (len == 0)
		return (0);
	buf[0] = '\0';
	mtx_lock(&nvga_mtx);
	for (j = 0; j < nvga_rules.njails && !full; j++) {
		g = &nvga_rules.jails[j];
		n = snprintf(tmp, sizeof(tmp), "%s%d:", j ? ";" : "",
		    g->jail_id);
		if (n < 0 || (size_t)n >= sizeof(tmp))
			break;
		off = nvga_fmt_add(buf, len, off, &full, tmp);
		for (u = 0; u < g->nunits && !full; u++) {
			n = snprintf(tmp, sizeof(tmp), "%s%d", u ? "," : "",
			    g->units[u]);
			if (n < 0 || (size_t)n >= sizeof(tmp))
				break;
			off = nvga_fmt_add(buf, len, off, &full, tmp);
		}
	}
	mtx_unlock(&nvga_mtx);
	return ((int)off);
}

/*
 * the two tables of totals, and the mark each of them is written with:
 * "u1001:524288" for a uid, "j3:1048576" for a jail.
 */
static const struct nvga_counter *const nvga_total_tables[2] = {
	nvga_uid_totals, nvga_jail_totals
};
static const char nvga_total_marks[2] = { 'u', 'j' };

/*
 * nvga_totals_format - the totals of the users and of the jails, in the
 * string form the sysctl shows.
 *
 * The two are the same walk over the same kind of table, with a different
 * mark in front of the number, so one function does both.
 *
 * The walk stops when the buffer is full (*full) or when every slot is
 * empty.  *first is cleared when the first total is written, so that the
 * totals are separated by one comma and there is none in front.
 */
static void
nvga_totals_format(char *buf, size_t len, size_t *off, int *full, int *first)
{
	char tmp[64];
	const struct nvga_counter *tab;
	int t, i, n;

	for (t = 0; t < 2 && !*full; t++) {
		tab = nvga_total_tables[t];
		for (i = 0; i < NVGA_UID_SLOTS && !*full; i++) {
			if (!tab[i].used || tab[i].bytes == 0)
				continue;
			n = snprintf(tmp, sizeof(tmp), "%s%c%u:%llu",
			    *first ? "" : ",", nvga_total_marks[t], tab[i].uid,
			    (unsigned long long)tab[i].bytes);
			if (n < 0 || (size_t)n >= sizeof(tmp))
				break;
			*off = nvga_fmt_add(buf, len, *off, full, tmp);
			*first = 0;
		}
	}
}

/*
 * nvga_uids_format - the wired memory of each uid that holds some, and of
 * each jail that holds some, in the string form the sysctl shows.
 */
static int
nvga_uids_format(char *buf, size_t len)
{
	size_t off = 0;
	int first = 1, full = 0;

	if (len == 0)
		return (0);
	buf[0] = '\0';
	mtx_lock(&nvga_mtx);
	nvga_totals_format(buf, len, &off, &full, &first);
	mtx_unlock(&nvga_mtx);
	return ((int)off);
}

/* ---- the sysctls: the state of the check and of the accounting ---- */

/*
 * nvga_sysctl_write_allowed - may the caller change the state?
 *
 * The state sysctls are under the hw.nvidia node, and the mode of that
 * node is not in this tree: the check does not lean on it.  Only the
 * superuser may change the rules and the limits: a user that may open a
 * node may not hand a jail every GPU.
 */
static int
nvga_sysctl_write_allowed(void)
{
	struct ucred *cred = curthread->td_ucred;

	if (cred == NULL)
		return (EPERM);
	if (cred->cr_uid != 0)
		return (EPERM);
	/* the root of a jail is not the root of the host: it grants nothing */
	if (jailed(cred))
		return (EPERM);
	return (0);
}

static int
nvga_sysctl_access(SYSCTL_HANDLER_ARGS)
{
	int value = 1;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

static int
nvga_sysctl_kernel_accounting(SYSCTL_HANDLER_ARGS)
{
	int value = NVGA_KERNEL_ACCOUNTING;

#ifdef RACCT
	/* options RACCT is compiled in, but kern.racct.enable=0 charges nothing */
	if (racct_enable == 0)
		value = 0;
#endif
	(void)oidp;
	(void)arg1;
	(void)arg2;
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

static int
nvga_sysctl_group(SYSCTL_HANDLER_ARGS)
{
	int value = (int)nvga_device_gid();

	(void)oidp;
	(void)arg1;
	(void)arg2;
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

static int
nvga_sysctl_denied(SYSCTL_HANDLER_ARGS)
{
	int64_t value;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	mtx_lock(&nvga_mtx);
	value = (int64_t)nvga_denied_attaches;
	mtx_unlock(&nvga_mtx);
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

static int
nvga_sysctl_wired_bytes(SYSCTL_HANDLER_ARGS)
{
	int64_t value;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	mtx_lock(&nvga_mtx);
	value = (int64_t)nvga_wired_total;
	mtx_unlock(&nvga_mtx);
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

static int
nvga_sysctl_wired_refused(SYSCTL_HANDLER_ARGS)
{
	int64_t value;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	mtx_lock(&nvga_mtx);
	value = (int64_t)nvga_refused_allocs;
	mtx_unlock(&nvga_mtx);
	return (SYSCTL_OUT(req, &value, sizeof(value)));
}

/*
 * nvga_sysctl_wired_limit - the limit of one credential, in bytes.  0 is
 * no limit.  The limit is asked of the allocation that comes next; a limit
 * that is set under the total that is already held does not take the memory
 * back.
 */
static int
nvga_sysctl_wired_limit(SYSCTL_HANDLER_ARGS)
{
	int64_t value;
	int error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	if (req->newptr == NULL) {
		mtx_lock(&nvga_mtx);
		value = (int64_t)nvga_wired_limit;
		mtx_unlock(&nvga_mtx);
		return (SYSCTL_OUT(req, &value, sizeof(value)));
	}
	error = nvga_sysctl_write_allowed();
	if (error != 0)
		return (error);
	error = SYSCTL_IN(req, &value, sizeof(value));
	if (error)
		return (error);
	if (value < 0)
		return (EINVAL);
	mtx_lock(&nvga_mtx);
	nvga_wired_limit = (uint64_t)value;
	mtx_unlock(&nvga_mtx);
	return (0);
}

/*
 * nvga_sysctl_wired_total_limit - the limit of the whole host, in bytes.
 */
static int
nvga_sysctl_wired_total_limit(SYSCTL_HANDLER_ARGS)
{
	int64_t value;
	int error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	if (req->newptr == NULL) {
		mtx_lock(&nvga_mtx);
		value = (int64_t)nvga_wired_total_limit;
		mtx_unlock(&nvga_mtx);
		return (SYSCTL_OUT(req, &value, sizeof(value)));
	}
	error = nvga_sysctl_write_allowed();
	if (error != 0)
		return (error);
	error = SYSCTL_IN(req, &value, sizeof(value));
	if (error)
		return (error);
	if (value < 0)
		return (EINVAL);
	mtx_lock(&nvga_mtx);
	nvga_wired_total_limit = (uint64_t)value;
	mtx_unlock(&nvga_mtx);
	return (0);
}
