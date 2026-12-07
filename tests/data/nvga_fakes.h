/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_fakes.h - the kernel, as far as driver/core/gpu-access/nvga_glue.c
 * needs it, for the userland test (tests/gpu_access_test.sh).
 *
 * The file is compiled with -DNVGA_FAKE_KERNEL, so it includes this instead
 * of the kernel headers.  The state the fakes share with the harness is
 * declared here and defined by the harness.
 */
#ifndef NVGA_FAKES_H_
#define NVGA_FAKES_H_

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/time.h>

#define	GID_VIDEO	44
#define	M_NVIDIA	0
#define	M_WAITOK	0
#define	RACCT_MEMLOCK	5
/* the fake kernel has RACCT unless the test asks for a kernel without it */
#ifndef NVGA_FAKE_NO_RACCT
#define	RACCT	1
extern int racct_enable;
#endif

typedef unsigned int u_int;
#define	nitems(x)	(sizeof(x) / sizeof((x)[0]))

#define	TUNABLE_INT_FETCH(path, var)	nvga_fake_tunable(path, var)

/* the state the fakes share with the harness */
extern uint64_t nvga_fake_racct_uid_bytes;
extern uint64_t nvga_fake_racct_jail_bytes;
extern uint64_t nvga_fake_racct_limit;
extern uint64_t nvga_fake_racct_usage;
extern int nvga_fake_racct_add_calls;
extern int nvga_fake_racct_sub_calls;
extern int nvga_fake_gid;
extern uid_t nvga_fake_racct_last_ruid;
extern int nvga_fake_ratelimit;

/*
 * The lock of the driver.
 *
 * A lock that is used before it is made is not a lock: the fake counts
 * every use of a lock that was not made, so that the harness can see it.
 */
struct mtx { int held; int made; };

struct prison { int pr_id; struct mtx pr_mtx; };

/* the host is a prison too: prison0, with the id 0, as in the kernel */
extern struct prison nvga_fake_prison0;
#define	prison0		nvga_fake_prison0

/*
 * The credential of the kernel.  The list of the groups is the kernel's
 * own (NGROUPS_MAX entries): the driver asks the credential about its
 * groups instead of copying them, so the fake keeps the same shape.
 */
#define	NVGA_FAKE_NGROUPS_MAX	1023

struct ucred {
	uid_t		cr_uid;
	uid_t		cr_ruid;
	gid_t		cr_gid;
	int		cr_ngroups;
	gid_t		cr_groups[NVGA_FAKE_NGROUPS_MAX];
	struct prison	*cr_prison;
	int		refs;
};

/* the credential of the host is in prison0; the fake also takes NULL for it */
#define	jailed(cred)	((cred)->cr_prison != NULL && (cred)->cr_prison != &prison0)

struct thread { struct ucred *td_ucred; };
struct proc { int id; int p_flag; };
#define	P_SYSTEM	0x200

extern struct thread nvga_fake_thread;
extern struct proc nvga_fake_proc;
#define	curthread	(&nvga_fake_thread)
#define	curproc		(&nvga_fake_proc)

static inline struct ucred *
crhold(struct ucred *cr)
{
	cr->refs++;
	return (cr);
}

static inline void
crfree(struct ucred *cr)
{
	cr->refs--;
}

/*
 * The kernel's own accounting of the memory a subject holds.
 *
 * The amount is charged to the container of the uid and to the container
 * of the jail, because the containers of a jail stand under the container
 * of the user: a user in a jail is charged twice over, once to the user
 * and once to the jail.
 */
static inline void
racct_add_cred(struct ucred *cred, int resource, uint64_t amount)
{
	(void)resource;
	nvga_fake_racct_add_calls++;
	nvga_fake_racct_last_ruid = cred->cr_ruid;
	nvga_fake_racct_uid_bytes += amount;
	if (jailed(cred))
		nvga_fake_racct_jail_bytes += amount;
}

static inline void
racct_sub_cred(struct ucred *cred, int resource, uint64_t amount)
{
	(void)resource;
	nvga_fake_racct_sub_calls++;
	nvga_fake_racct_uid_bytes -= amount;
	if (jailed(cred))
		nvga_fake_racct_jail_bytes -= amount;
}

/*
 * The rule of rctl(8) on the memorylocked resource: the cap of the
 * subject, and no rule at all when the cap is UINT64_MAX.
 */
static inline uint64_t
racct_get_limit(struct proc *p, int resource)
{
	(void)p;
	(void)resource;
	return (nvga_fake_racct_limit);
}

/*
 * What the process may still keep under the rule.
 *
 * The kernel's answer takes the memory the subject already holds into
 * account, so the memory the driver has charged is part of it: a cap of
 * zero is a cap of zero, and a rule of zero denies every amount.
 */
static inline uint64_t
racct_get_available(struct proc *p, int resource)
{
	uint64_t limit, used;

	(void)p;
	(void)resource;
	limit = nvga_fake_racct_limit;
	if (limit == UINT64_MAX)
		return (UINT64_MAX);
	used = nvga_fake_racct_usage + nvga_fake_racct_uid_bytes;
	if (limit <= used)
		return (0);
	return (limit - used);
}

/*
 * How many fake mutexes are held, and how many allocations were made
 * while one was held.  An allocation that can wait (M_WAITOK) sleeps, and
 * a thread that sleeps while it holds a mutex panics the kernel: the
 * fake counts it, so the harness can see it.
 */
extern int nvga_fake_mtx_held;
extern int nvga_fake_malloc_under_lock;
extern int nvga_fake_mtx_unmade;

#define	MTX_DEF		0

static inline void
mtx_init(struct mtx *m, const char *name, const char *type, int opts)
{
	(void)name;
	(void)type;
	(void)opts;
	m->held = 0;
	m->made = 1;
}

static inline void
mtx_destroy(struct mtx *m)
{
	m->made = 0;
}

static inline void
mtx_lock(struct mtx *m)
{
	if (!m->made)
		nvga_fake_mtx_unmade++;
	m->held++;
	nvga_fake_mtx_held++;
}

static inline void
mtx_unlock(struct mtx *m)
{
	m->held--;
	nvga_fake_mtx_held--;
}

/*
 * The jails.  prison_find() hands back the running jail of an id,
 * locked, as the kernel does, and nothing for an id no jail has; the OSD of
 * a jail is the kernel's per-jail slot, kept here by the id of the jail and
 * dropped by nvga_fake_jail_destroy() as the kernel drops it when the jail
 * is destroyed.  The harness checks that every hold is given back.
 */
#define	NVGA_FAKE_JAIL_MAX	4096
extern int nvga_fake_jail_gone[NVGA_FAKE_JAIL_MAX];
extern void *nvga_fake_osd[NVGA_FAKE_JAIL_MAX];
extern int nvga_fake_osd_slot;
extern int nvga_fake_prison_holds;
extern int nvga_fake_osd_fail;
extern int nvga_fake_osd_set_calls;
struct prison *prison_find(int prid);
extern int nvga_fake_jail_dying[NVGA_FAKE_JAIL_MAX];
void nvga_fake_jail_destroy(int prid);

static inline int
prison_isalive(const struct prison *pr)
{
	return (!nvga_fake_jail_dying[pr->pr_id]);
}

static inline void
prison_hold_locked(struct prison *pr)
{
	(void)pr;
	nvga_fake_prison_holds++;
}

static inline void
prison_free(struct prison *pr)
{
	(void)pr;
	nvga_fake_prison_holds--;
}

static inline u_int
osd_jail_register(void *destructor, void *methods)
{
	(void)destructor;
	(void)methods;
	return ((u_int)++nvga_fake_osd_slot);
}

static inline void
osd_jail_deregister(u_int slot)
{
	(void)slot;
}

static inline void *
osd_jail_get(struct prison *pr, u_int slot)
{
	(void)slot;
	if (pr->pr_id < 0 || pr->pr_id >= NVGA_FAKE_JAIL_MAX)
		return (NULL);
	return (nvga_fake_osd[pr->pr_id]);
}

static inline int
osd_jail_set(struct prison *pr, u_int slot, void *value)
{
	(void)slot;
	nvga_fake_osd_set_calls++;
	if (nvga_fake_osd_fail)
		return (ENOMEM);
	nvga_fake_osd[pr->pr_id] = value;
	return (0);
}

/* the stamp lock and the list lock of the jails: sx(9) in the kernel */
struct sx { int held; };
static inline void sx_init(struct sx *x, const char *name) { (void)name; x->held = 0; }
static inline void sx_destroy(struct sx *x) { x->held = 0; }
static inline void sx_xlock(struct sx *x) { x->held++; }
static inline void sx_xunlock(struct sx *x) { x->held--; }
static inline void sx_slock(struct sx *x) { x->held++; }
static inline void sx_sunlock(struct sx *x) { x->held--; }
extern struct sx allprison_lock;

/* the device class: the units of the GPUs */
struct device { int unit; };
struct nv_state { uint32_t gpu_id; };
struct nvidia_softc { struct device *dev; struct nv_state *nv_state; };
struct devclass { unsigned int dc_nunits; struct nvidia_softc *softc[8]; };

extern struct devclass *nvidia_devclass;

static inline struct nvidia_softc *
devclass_get_softc(struct devclass *dc, unsigned int unit)
{
	if (dc == NULL || unit >= dc->dc_nunits)
		return (NULL);
	return (dc->softc[unit]);
}

static inline int
devclass_get_maxunit(struct devclass *dc)
{
	if (dc == NULL || dc->dc_nunits == 0)
		return (-1);
	return ((int)dc->dc_nunits - 1);
}

static inline int
device_get_unit(struct device *dev)
{
	return (dev->unit);
}

/* the sysctls */
struct sysctl_oid { unsigned int oid_name; };
struct sysctl_ctx_list { int dummy; };
struct sysctl_req {
	char	*oldbuf;
	size_t	oldlen;
	size_t	oldidx;
	char	*newbuf;
	size_t	newlen;
	size_t	newidx;
	void	*newptr;
};

/* the sysctls the glue registered, so the harness can read the state the
 * way a user reads it: through the sysctls */
struct nvga_fake_sysctl {
	const char	*name;
	int		access;		/* the type and the flags of the variable */
	int		flags;		/* CTLFLAG_RD or CTLFLAG_RW */
	int		(*handler)(struct sysctl_oid *, void *, intmax_t,
			    struct sysctl_req *);
};
#define	NVGA_FAKE_SYSCTL_MAX	16
extern struct nvga_fake_sysctl nvga_fake_sysctls[NVGA_FAKE_SYSCTL_MAX];
extern int nvga_fake_nsysctls;

/*
 * The number of bytes the last read copied.  A handler that hands over
 * more bytes than its own string holds has read past the end of that
 * string: the harness compares the two.
 */
extern size_t nvga_fake_out_len;

/*
 * The last message the driver wrote to the kernel's log, so that the
 * harness can see which limit refused an allocation.
 */
extern char nvga_fake_log[512];
extern int nvga_fake_log_calls;

#define	SYSCTL_HANDLER_ARGS	struct sysctl_oid *oidp, void *arg1, \
		    intmax_t arg2, struct sysctl_req *req
#define	SYSCTL_OUT(req, buf, len)	nvga_fake_out(req, buf, len)
#define	SYSCTL_IN(req, buf, len)	nvga_fake_in(req, buf, len)
#define	SYSCTL_CHILDREN(parent)	(parent)
#define	SYSCTL_ADD_PROC(ctx, oid, oidname, name, access, ptr, arg, handler, fmt, desc) \
	nvga_fake_sysctl_add(name, access, handler)
#define	OID_AUTO		0
#define	CTLTYPE_INT		1
#define	CTLTYPE_LONG		2
#define	CTLTYPE_STRING		3
/* the type lives in the low bits; the flags are above them, as in the
 * kernel's own sysctl.h */
#define	CTLTYPE_MASK		0xf
#define	CTLFLAG_RD		0x10
#define	CTLFLAG_RW		0x20
#define	CTLFLAG_DYN		0x40

int nvga_fake_sysctl_add(const char *name, int access,
    int (*handler)(struct sysctl_oid *, void *, intmax_t,
    struct sysctl_req *));
int nvga_fake_out(struct sysctl_req *req, const void *buf, size_t len);
int nvga_fake_in(struct sysctl_req *req, void *buf, size_t len);
int nvga_fake_tunable(const char *path, int *var);

/*
 * The kernel's log: the message of the driver is kept, so that the
 * harness can see why an allocation was refused.
 */
#define	LOG_NOTICE	5
#define	log(level, fmt, ...)	nvga_fake_log_write(level, fmt, ##__VA_ARGS__)

void nvga_fake_log_write(int level, const char *fmt, ...);

/* the rate limit of the log: the harness can switch it on */
static inline int
ppsratecheck(struct timeval *last, int *count, int pps)
{
	(void)last;
	(void)count;
	(void)pps;
	return (!nvga_fake_ratelimit);
}

/* malloc/free with the kernel's shape */
static inline void *
nvga_fake_malloc(size_t n)
{
	if (nvga_fake_mtx_held > 0)
		nvga_fake_malloc_under_lock++;
	return (calloc(1, n));
}

static inline void
nvga_fake_free(void *p)
{
	free(p);
}

#define	malloc(n, t, f)	nvga_fake_malloc(n)
#define	free(p, t)	nvga_fake_free(p)

#endif /* NVGA_FAKES_H_ */
