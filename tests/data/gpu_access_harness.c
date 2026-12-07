/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness.c - runs the REAL GPU access check and the REAL wired
 * memory accounting (driver/core/gpu-access/nvga_glue.c, or a mutant of it)
 * in userland against fakes of the kernel (tests/data/nvga_fakes.h).
 *
 * The state is read the way a user reads it: through the sysctls the glue
 * registered.  One scenario per run, so every scenario starts with a clean
 * state.
 *
 * Run: gpu_access_harness <scenario>
 * Exit 0 only when the scenario holds.
 */
#include "nvga_fakes.h"

#undef malloc
#undef free

#include "nvga_glue.h"

/* ---- the shared state of the fakes ---- */

uint64_t nvga_fake_racct_uid_bytes;
uint64_t nvga_fake_racct_jail_bytes;
uint64_t nvga_fake_racct_limit;
uint64_t nvga_fake_racct_usage;
int nvga_fake_racct_add_calls;
int nvga_fake_racct_sub_calls;
int nvga_fake_gid = -1;
struct thread nvga_fake_thread;
struct proc nvga_fake_proc;
struct devclass *nvidia_devclass;
struct nvga_fake_sysctl nvga_fake_sysctls[NVGA_FAKE_SYSCTL_MAX];
int nvga_fake_nsysctls;
size_t nvga_fake_out_len;
int nvga_fake_mtx_held;
int nvga_fake_malloc_under_lock;
int nvga_fake_mtx_unmade;
char nvga_fake_log[512];
int nvga_fake_log_calls;
struct prison nvga_fake_prison0;
uid_t nvga_fake_racct_last_ruid;
int nvga_fake_ratelimit;
int nvga_fake_log_level;
int nvga_fake_jail_gone[NVGA_FAKE_JAIL_MAX];
void *nvga_fake_osd[NVGA_FAKE_JAIL_MAX];
int nvga_fake_osd_slot;
int nvga_fake_prison_holds;
int nvga_fake_osd_fail;
int nvga_fake_jail_dying[NVGA_FAKE_JAIL_MAX];
struct sx allprison_lock;
int nvga_fake_osd_set_calls;
static struct prison nvga_fake_jails[NVGA_FAKE_JAIL_MAX];

/* the running jail of an id, locked, as the kernel hands it back */
struct prison *
prison_find(int prid)
{
	struct prison *pr;

	if (prid < 0 || prid >= NVGA_FAKE_JAIL_MAX || nvga_fake_jail_gone[prid])
		return (NULL);
	pr = &nvga_fake_jails[prid];
	pr->pr_id = prid;
	pr->pr_mtx.made = 1;
	mtx_lock(&pr->pr_mtx);
	return (pr);
}

/* the jail is destroyed: the kernel drops its OSD, and the id is free */
void
nvga_fake_jail_destroy(int prid)
{
	nvga_fake_osd[prid] = NULL;
}

int
nvga_fake_sysctl_add(const char *name, int access,
    int (*handler)(struct sysctl_oid *, void *, intmax_t,
    struct sysctl_req *))
{
	if (nvga_fake_nsysctls >= NVGA_FAKE_SYSCTL_MAX)
		return (-1);
	nvga_fake_sysctls[nvga_fake_nsysctls].name = name;
	nvga_fake_sysctls[nvga_fake_nsysctls].access = access;
	nvga_fake_sysctls[nvga_fake_nsysctls].flags = access & ~CTLTYPE_MASK;
	nvga_fake_sysctls[nvga_fake_nsysctls].handler = handler;
	nvga_fake_nsysctls++;
	return (0);
}

int
nvga_fake_out(struct sysctl_req *req, const void *buf, size_t len)
{
	if (req->oldbuf == NULL)
		return (0);
	if (req->oldlen - req->oldidx < len)
		return (EINVAL);
	memcpy(req->oldbuf + req->oldidx, buf, len);
	req->oldidx += len;
	nvga_fake_out_len = len;
	return (0);
}

int
nvga_fake_in(struct sysctl_req *req, void *buf, size_t len)
{
	size_t have;

	if (req->newbuf == NULL)
		return (EINVAL);
	have = req->newlen - req->newidx;
	if (have > len)
		have = len;
	memcpy(buf, req->newbuf + req->newidx, have);
	req->newidx += have;
	return (0);
}

int
nvga_fake_tunable(const char *path, int *var)
{
	(void)path;
	if (nvga_fake_gid >= 0)
		*var = nvga_fake_gid;
	return (0);
}

void
nvga_fake_log_write(int level, const char *fmt, ...)
{
	va_list ap;

	nvga_fake_log_level = level;
	va_start(ap, fmt);
	vsnprintf(nvga_fake_log, sizeof(nvga_fake_log), fmt, ap);
	va_end(ap);
	nvga_fake_log_calls++;
}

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

/*
 * scenario_kernel - a thread of the kernel has no credential.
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

/*
 * scenario_sysctl - the state is written by the superuser only, and a
 * read that does not fit says so.
 */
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

/*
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

int
main(int argc, char **argv)
{
	const char *name;
	size_t i;

	if (argc < 2) {
		printf("usage: %s <scenario>\n", argv[0]);
		return (2);
	}
	name = argv[1];
	setup();
	for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(name, scenarios[i].name) == 0)
			break;
	}
	if (i == sizeof(scenarios) / sizeof(scenarios[0])) {
		printf("unknown scenario %s\n", name);
		return (2);
	}
	scenarios[i].run();

	/*
	 * An allocation that can wait sleeps, and a thread that sleeps while
	 * it holds a mutex panics the kernel.  Nothing may be allocated while
	 * the driver's lock is held.
	 */
	CHECK(nvga_fake_malloc_under_lock == 0,
	    "%d allocation(s) were made while the lock was held",
	    nvga_fake_malloc_under_lock);
	CHECK(nvga_fake_mtx_held == 0, "the lock was not released (%d)",
	    nvga_fake_mtx_held);
	CHECK(nvga_fake_mtx_unmade == 0,
	    "the lock was used %d time(s) before it was made",
	    nvga_fake_mtx_unmade);
	CHECK(nvga_fake_prison_holds == 0, "%d hold(s) on a jail were not given back",
	    nvga_fake_prison_holds);

	if (fails != 0) {
		printf("FAIL %d check(s) in %s\n", fails, name);
		return (1);
	}
	printf("ok %s\n", name);
	return (0);
}
