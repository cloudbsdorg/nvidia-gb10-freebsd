/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness_fakes.c - the fakes of the kernel the glue runs against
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
