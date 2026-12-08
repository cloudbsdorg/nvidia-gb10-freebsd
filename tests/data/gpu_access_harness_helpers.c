/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_helpers.c - the checks the sysctl helpers and the setup of a scenario
 */
/* ---- the scenarios ---- */

static int fails;

#define	CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct device dev0, dev1;
static struct nv_state nv0, nv1;
static struct nvidia_softc sc0, sc1;
static struct devclass dc;
static struct ucred cred_plain, cred_group, cred_jail, cred_jailroot;
static struct ucred cred_root;
static struct prison jail3, jail4;
/* the owners of the clients: the open files of the callers */
static int own_a, own_b;

/* the sysctls, read and written the way a user does */
static int
sysctl_handler(const char *name)
{
	int i;

	for (i = 0; i < nvga_fake_nsysctls; i++) {
		if (strcmp(nvga_fake_sysctls[i].name, name) == 0)
			return (i);
	}
	return (-1);
}

/*
 * The state of one sysctl: its width and its flags.  The flags say whether
 * the variable may be written, and the harness holds the driver to them.
 */
static int
sysctl_flags(const char *name)
{
	int i;

	i = sysctl_handler(name);
	if (i < 0)
		return (-1);
	return (nvga_fake_sysctls[i].flags);
}

static int64_t
sysctl_read_int(const char *name, int width)
{
	char buf[1024];
	struct sysctl_req req;
	int64_t value = 0;
	int32_t v32;
	int i, real_width;

	i = sysctl_handler(name);
	if (i < 0)
		return (-1);
	/*
	 * The value is read with the width the sysctl was registered with:
	 * a 32-bit sysctl that holds a byte count is cut at 2 GiB, and the
	 * harness must see that.
	 */
	real_width = ((nvga_fake_sysctls[i].access & CTLTYPE_MASK) == CTLTYPE_LONG) ?
	    8 : 4;
	if (real_width != width) {
		fails++;
		printf("FAIL %s: the width of %s is %d, not %d\n",
		    __FILE__, name, real_width, width);
	}
	memset(&req, 0, sizeof(req));
	memset(buf, 0, sizeof(buf));
	req.oldbuf = buf;
	req.oldlen = sizeof(buf);
	nvga_fake_sysctls[i].handler(NULL, NULL, 0, &req);
	if (real_width == 8)
		memcpy(&value, buf, sizeof(int64_t));
	else {
		memcpy(&v32, buf, sizeof(int32_t));
		value = v32;
	}
	return (value);
}

/*
 * The same read, with a buffer that is too small: the handler must say
 * that it could not hand the whole value over.
 */
static int
sysctl_read_int_short(const char *name, size_t len)
{
	struct sysctl_req req;
	char buf[1024];
	int i;

	i = sysctl_handler(name);
	if (i < 0)
		return (EINVAL);
	memset(&req, 0, sizeof(req));
	memset(buf, 0, sizeof(buf));
	req.oldbuf = buf;
	req.oldlen = len;
	return (nvga_fake_sysctls[i].handler(NULL, NULL, 0, &req));
}

/* a write of raw bytes: the width of the value is the caller's choice */
static int
sysctl_write_raw(const char *name, const void *value, size_t len)
{
	char buf[1024];
	struct sysctl_req req;
	int i;

	i = sysctl_handler(name);
	if (i < 0)
		return (EINVAL);
	memset(&req, 0, sizeof(req));
	memset(buf, 0, sizeof(buf));
	memcpy(buf, value, len);
	req.newbuf = buf;
	req.newlen = len;
	req.newidx = 0;
	req.newptr = (void *)1;
	return (nvga_fake_sysctls[i].handler(NULL, NULL, 0, &req));
}

static int
sysctl_write_int(const char *name, int64_t value)
{
	return (sysctl_write_raw(name, &value, sizeof(value)));
}

static int
sysctl_write_string(const char *name, const char *s)
{
	char *buf;
	struct sysctl_req req;
	int i, r;

	i = sysctl_handler(name);
	if (i < 0)
		return (EINVAL);
	memset(&req, 0, sizeof(req));
	buf = calloc(1, strlen(s) + 1);
	memcpy(buf, s, strlen(s));
	req.newbuf = buf;
	req.newlen = strlen(s);
	req.newidx = 0;
	req.newptr = (void *)1;
	r = nvga_fake_sysctls[i].handler(NULL, NULL, 0, &req);
	free(buf);
	return (r);
}

static int
sysctl_read_string(const char *name, char *out, size_t len)
{
	struct sysctl_req req;
	int i;

	i = sysctl_handler(name);
	if (i < 0)
		return (EINVAL);
	memset(&req, 0, sizeof(req));
	memset(out, 0, len);
	req.oldbuf = out;
	req.oldlen = len;
	nvga_fake_out_len = 0;
	return (nvga_fake_sysctls[i].handler(NULL, NULL, 0, &req));
}

static void
setup(void)
{
	memset(&dc, 0, sizeof(dc));
	dev0.unit = 0;
	dev1.unit = 1;
	nv0.gpu_id = 0xC1D00000;
	nv1.gpu_id = 0xC1D00001;
	sc0.dev = &dev0;
	sc0.nv_state = &nv0;
	sc1.dev = &dev1;
	sc1.nv_state = &nv1;
	dc.dc_nunits = 2;
	dc.softc[0] = &sc0;
	dc.softc[1] = &sc1;
	nvidia_devclass = &dc;

	memset(&cred_plain, 0, sizeof(cred_plain));
	cred_plain.cr_uid = 1000;
	cred_plain.cr_ruid = 1000;
	cred_plain.cr_gid = 1000;

	memset(&cred_group, 0, sizeof(cred_group));
	cred_group.cr_uid = 1001;
	cred_group.cr_ruid = 1001;
	cred_group.cr_gid = 1000;
	cred_group.cr_ngroups = 1;
	cred_group.cr_groups[0] = GID_VIDEO;

	memset(&cred_jail, 0, sizeof(cred_jail));
	jail3.pr_id = 3;
	cred_jail.cr_uid = 1002;
	cred_jail.cr_ruid = 1002;
	cred_jail.cr_gid = 1002;
	cred_jail.cr_ngroups = 1;
	cred_jail.cr_groups[0] = GID_VIDEO;
	cred_jail.cr_prison = &jail3;

	memset(&cred_jailroot, 0, sizeof(cred_jailroot));
	jail4.pr_id = 4;
	cred_jailroot.cr_uid = 0;
	cred_jailroot.cr_ruid = 0;
	cred_jailroot.cr_gid = 0;
	cred_jailroot.cr_prison = &jail4;

	memset(&cred_root, 0, sizeof(cred_root));

	/* a credential of the host is in prison0, as it is in the kernel */
	cred_plain.cr_prison = &prison0;
	cred_group.cr_prison = &prison0;
	cred_root.cr_prison = &prison0;

	nvga_fake_thread.td_ucred = &cred_group;
	nvga_fake_racct_uid_bytes = 0;
	nvga_fake_racct_jail_bytes = 0;
	nvga_fake_racct_limit = UINT64_MAX;
	nvga_fake_racct_usage = 0;
	nvga_fake_racct_add_calls = 0;
	nvga_fake_racct_sub_calls = 0;
	nvga_fake_gid = -1;
	nvga_fake_mtx_held = 0;
	nvga_fake_malloc_under_lock = 0;
	nvga_fake_mtx_unmade = 0;
	nvga_fake_log[0] = '\0';
	nvga_fake_log_calls = 0;

	nvga_init();
	nvga_sysctl_init(NULL, NULL);
}

/* the state of the rules is written by the superuser */
static void
as_root(void)
{
	nvga_fake_thread.td_ucred = &cred_root;
}
