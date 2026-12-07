/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_glue.c - the GPU access check (Track #2374) and the wired GPU memory
 * accounting (Track #2376).  Our own file, compiled into nvidia.ko; the
 * rules are in nvga_policy.h and the interface is in nvga_glue.h.
 *
 * The access check answers two questions:
 *   - may this credential use this GPU?  (nvga_may_use_unit())
 *   - may this caller attach this GPU?  (nvga_check_attach())
 * The credential is the one of the calling thread, and the answer is per
 * credential and per jail: outside a jail the group that owns the device
 * nodes decides, in a jail the grant the administrator gave that jail
 * decides.  A jail is granted nothing by default.
 *
 * The RM asks its own question from its own threads, where there is no
 * credential of a user behind the question.  The credential of the client
 * that attached the GPU is kept for that reason, and a question without a
 * credential behind it is refused: the check fails closed.
 *
 * The accounting charges the memory the RM takes to the credential that
 * asked for it.  On this board the GPU has no memory of its own: every
 * allocation is wired system RAM, so an allocation without a limit lets one
 * user take the host's memory.  The bytes are charged per uid and per jail,
 * the kernel's own racct containers are charged too (so the uid and the jail
 * see the wired memory of the GPU), and an allocation over a limit is
 * refused before the memory is handed out.
 *
 * Locking: nvga_mtx is a leaf lock.  It is taken around the tables and the
 * counters only; it is never held across an RM call, and it is never held
 * while the racct lock is taken (the racct calls are made with it dropped).
 */
#ifdef NVGA_FAKE_KERNEL
/*
 * The userland test (tests/gpu_access_test.sh) compiles this file against
 * fakes of the kernel: tests/data/nvga_fakes.h stands in for the kernel
 * headers below and for the kernel calls this file makes.
 */
#include "nvga_fakes.h"
#else
#include "nv.h"
#include "nv-freebsd.h"

#include <sys/param.h>
#include <sys/bus.h>
#include <sys/conf.h>
#include <sys/jail.h>
#include <sys/kernel.h>
#include <sys/mutex.h>
#include <sys/osd.h>
#include <sys/racct.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/sx.h>
#include <sys/syslog.h>
#include <sys/time.h>
#include <sys/ucred.h>
#endif

#include "nvga_glue.h"

/*
 * NVGA_KERNEL_ACCOUNTING - 1 when this module was built against a kernel
 * that has the RACCT option, so racct_add_cred(), racct_sub_cred() and
 * racct_get_available() are the kernel's own functions; 0 when it was not.
 * Without RACCT, <sys/racct.h> turns the three calls into inline no-ops
 * that charge nothing and report no rule, so the module does not make
 * them: the memory is then charged to the driver's own per-uid and per-jail
 * buckets only, and hw.nvidia.gpu_kernel_accounting says 0.  The build
 * (scripts/build-shim.sh) passes -DRACCT exactly when the kernel has it.
 */
#ifdef RACCT
#define	NVGA_KERNEL_ACCOUNTING	1
#else
#define	NVGA_KERNEL_ACCOUNTING	0
#endif
#include "nvga_nodes.h"

/*
 * The mode and the group of the RM nodes are in nvga_nodes.h, so
 * nvidia-modeset.ko, which makes a node of its own, carries the same rule
 * without needing a symbol of ours.
 */
gid_t
nvga_device_gid(void)
{
	return (nvga_nodes_gid());
}

mode_t
nvga_device_mode(void)
{
	return (NVGA_NODES_MODE);
}

/* the state of the check and of the accounting */
static struct mtx nvga_mtx;
static int nvga_ready;
static struct nvga_rules nvga_rules;
static struct nvga_counter nvga_uid_totals[NVGA_UID_SLOTS];
static struct nvga_counter nvga_jail_totals[NVGA_UID_SLOTS];
static uint64_t nvga_wired_total;
static uint64_t nvga_wired_limit;		/* per credential, 0: unlimited */
static uint64_t nvga_wired_total_limit;	/* host wide, 0: unlimited */
static uint64_t nvga_denied_attaches;
static uint64_t nvga_refused_allocs;
static int nvga_max_clients = NVGA_MAX_CLIENTS;	/* per GPU, set by the administrator */

/*
 * Which jail is which.  A jail id is handed out again when a jail is
 * removed, so a grant written for "jail 3" would otherwise pass to the
 * next jail that takes the id 3.  Each jail that a grant is written for
 * gets a generation number (never used twice), kept in the jail's own OSD
 * slot: the kernel drops that data when the jail is destroyed, so a new
 * jail with the same id has none and no grant applies to it until the
 * administrator writes the grants again.
 */
static u_int nvga_osd_slot;		/* 0: no slot (the driver is not up) */
static uint64_t nvga_jail_gen_next = 1;
static struct sx nvga_stamp_sx;		/* one stamp at a time: the jail's value is set once */

/*
 * The clients of each GPU unit: one record per attach, with the credential
 * that attached it and the owner (the open file of the client) that will
 * give it back.
 *
 * The RM asks whether it may use a GPU from its own threads, where there
 * is no credential of a user behind the question.  The question is then
 * about the clients that hold the GPU, and not about the thread that asks.
 * Every client is asked, and one that is no longer allowed refuses the
 * question: a revoked grant, or a client that is not allowed, is never
 * covered by the right of another one.  A GPU with no client has nobody to
 * ask, and the answer is then no.
 */
struct nvga_client {
	const void	*owner;		/* NULL: the record is free */
	uint32_t	gpu_id;		/* the GPU as the RM named it when it was attached */
	struct ucred	*cred;		/* a reference */
};

static struct nvga_client nvga_clients[NVGA_MAX_UNITS][NVGA_MAX_CLIENTS];

/*
 * The size of the buffer the two string sysctls are read into is in
 * nvga_policy.h: it is derived from the longest string the two of them can
 * hold, so that a read never cuts a string in half.
 */

/* one charged allocation: what the memory was charged to, and to how much */
struct nvga_charge {
	void		*private;
	uint64_t	bytes;
	struct ucred	*cred;		/* a reference: the release needs it */
	uint32_t	uid;
	int		jail_id;
	int		system;		/* the driver's own: only the host total holds it */
	struct nvga_charge *next;
};

static struct nvga_charge *nvga_charges;

/* the log of the refusals is rate limited: this many lines a second */
#define	NVGA_LOG_PPS	5
static struct timeval nvga_log_last;
static int nvga_log_count;

/*
 * nvga_init - the rules in force: the group that owns the RM nodes and the
 * host root's right to use every GPU.  Called when the driver attaches,
 * before any client can ask for a GPU.
 *
 * The lock is made here, before it is used: a lock that is used before it
 * is made is not a lock.
 */
void
nvga_init(void)
{
	if (nvga_ready)
		return;
	mtx_init(&nvga_mtx, "nvga", NULL, MTX_DEF);
	sx_init(&nvga_stamp_sx, "nvga stamp");
	nvga_osd_slot = osd_jail_register(NULL, NULL);
	nvga_ready = 1;
	mtx_lock(&nvga_mtx);
	nvga_rules.node_gid = (uint32_t)nvga_device_gid();
	nvga_rules.allow_root = 1;
	nvga_rules.njails = 0;
	mtx_unlock(&nvga_mtx);
	if (NVGA_KERNEL_ACCOUNTING)
		printf("nvidia: GPU wired memory is charged to the kernel's "
		    "accounting (memorylocked): rctl(8) rules apply\n");
	else
		printf("nvidia: built without RACCT: rctl(8) memorylocked rules "
		    "do not apply to GPU memory; hw.nvidia.gpu_wired_limit "
		    "still does; rebuild with NVGA_RACCT=yes for a kernel "
		    "with options RACCT\n");
}

/*
 * nvga_fini - the state of the check and of the accounting is gone with the
 * driver.  The clients and the charges that are still held are given back,
 * and the lock is destroyed.
 *
 * It is called when the driver unloads, after the control device has been
 * found closed and the RM has shut down: no client and no sysctl is in
 * flight.  The calls that could still arrive find the state not ready and
 * change nothing.
 */
void
nvga_fini(void)
{
	struct nvga_charge *ch, *list;
	struct ucred *cred;
	int i, j;

	if (!nvga_ready)
		return;
	mtx_lock(&nvga_mtx);
	nvga_ready = 0;
	list = nvga_charges;
	nvga_charges = NULL;
	memset(nvga_uid_totals, 0, sizeof(nvga_uid_totals));
	memset(nvga_jail_totals, 0, sizeof(nvga_jail_totals));
	nvga_wired_total = 0;
	nvga_wired_limit = 0;
	nvga_wired_total_limit = 0;
	nvga_denied_attaches = 0;
	nvga_refused_allocs = 0;
	nvga_max_clients = NVGA_MAX_CLIENTS;
	memset(&nvga_log_last, 0, sizeof(nvga_log_last));
	nvga_log_count = 0;
	mtx_unlock(&nvga_mtx);

	/* the clients: one record at a time, the credential freed unlocked */
	for (i = 0; i < NVGA_MAX_UNITS; i++) {
		for (j = 0; j < NVGA_MAX_CLIENTS; j++) {
			mtx_lock(&nvga_mtx);
			cred = nvga_clients[i][j].cred;
			nvga_clients[i][j].owner = NULL;
			nvga_clients[i][j].cred = NULL;
			mtx_unlock(&nvga_mtx);
			if (cred != NULL)
				crfree(cred);
		}
	}
	mtx_destroy(&nvga_mtx);
	if (nvga_osd_slot != 0)
		osd_jail_deregister(nvga_osd_slot);
	nvga_osd_slot = 0;
	sx_destroy(&nvga_stamp_sx);

	while ((ch = list) != NULL) {
		list = ch->next;
		if (ch->cred != NULL) {
#ifdef RACCT
			racct_sub_cred(ch->cred, RACCT_MEMLOCK, ch->bytes);
#endif
			crfree(ch->cred);
		}
		free(ch, M_NVIDIA);
	}
}

/*
 * nvga_jail_generation - which jail of its id this is: the number the
 * administrator's grants were stamped with, or 0 for a jail no grant was
 * written for.
 */
static uint64_t
nvga_jail_generation(struct prison *pr)
{
	if (pr == NULL || nvga_osd_slot == 0)
		return (0);
	return ((uint64_t)(uintptr_t)osd_jail_get(pr, nvga_osd_slot));
}

/*
 * nvga_jail_stamp - give the running jail with this id its generation
 * (through genp), numbering it when it has no number yet; 0 when no live jail
 * has the id.  A jail that is not running binds the grant to nobody (0, and
 * no error); a number that cannot be kept is ENOMEM (nothing was written, and
 * the write of the grants fails with it, so a write that succeeded did record
 * what it said); a driver with no OSD slot is ENXIO.
 *
 * The jail is looked up under the list of the jails (a jail that is being
 * removed does not count), and it is held, not locked, while the OSD is
 * set: setting it may sleep.  The stamps are taken one at a time, so a
 * jail is given one number.  No lock of the driver is held by the caller.
 */
static int
nvga_jail_stamp(int jail_id, uint64_t *genp)
{
	struct prison *pr;
	uint64_t gen;
	int error = 0;

	*genp = 0;
	if (nvga_osd_slot == 0)
		return (ENXIO);
	sx_slock(&allprison_lock);
	pr = prison_find(jail_id);
	if (pr != NULL) {
		if (prison_isalive(pr)) {
			prison_hold_locked(pr);
			mtx_unlock(&pr->pr_mtx);
		} else {
			mtx_unlock(&pr->pr_mtx);
			pr = NULL;
		}
	}
	sx_sunlock(&allprison_lock);
	if (pr == NULL)
		return (0);		/* no live jail has the id: the grant binds none */
	sx_xlock(&nvga_stamp_sx);
	gen = nvga_jail_generation(pr);
	if (gen == 0) {
		mtx_lock(&nvga_mtx);
		gen = nvga_jail_gen_next++;
		mtx_unlock(&nvga_mtx);
		if (osd_jail_set(pr, nvga_osd_slot, (void *)(uintptr_t)gen) != 0) {
			gen = 0;
			error = ENOMEM;
		}
	}
	sx_xunlock(&nvga_stamp_sx);
	prison_free(pr);
	*genp = gen;
	return (error);
}

/*
 * nvga_cred_snapshot - the facts about a credential that the policy needs.
 *
 * The effective uid decides the access (it is the uid the kernel checks
 * the nodes against).  The real uid decides the accounting, because the
 * kernel's own accounting (racct) charges the container of the real uid:
 * the bucket of the driver and the rule of rctl(8) then name one subject.
 *
 * The group list is the one of the credential itself: it is not copied and
 * not cut short, so the group test cannot differ from the kernel's own
 * test of the node's permission.  The effective gid counts as a group of
 * its own, as it does in the kernel.
 */
static void
nvga_cred_snapshot(const struct ucred *cred, struct nvga_cred *out)
{
	memset(out, 0, sizeof(*out));
	if (cred == NULL) {
		/*
		 * A thread of the kernel has no credential: this is the
		 * driver's own work, not a user's.  It is charged to the
		 * system, and it is not a right to use a GPU.
		 */
		out->uid = 0;
		out->ruid = 0;
		out->jail_id = -1;
		return;
	}
	out->uid = cred->cr_uid;
	out->ruid = cred->cr_ruid;
	out->egid = (uint32_t)cred->cr_gid;
	out->groups = (const uint32_t *)cred->cr_groups;
	out->ngroups = cred->cr_ngroups;
	/*
	 * The host is a prison too: prison0, whose id is 0.  A credential of
	 * the host is not in a jail, and must not be decided by the grant of
	 * a jail that is not there.
	 */
	out->jail_id = jailed(cred) ? cred->cr_prison->pr_id : -1;
	out->jail_gen = jailed(cred) ? nvga_jail_generation(cred->cr_prison) : 0;
}

/*
 * nvga_unit_of_gpu - the unit of the device node of this RM GPU, or -1 when
 * there is no such GPU.  The unit is the number of the device node
 * (/dev/nvidiaN); it is never assumed, it is looked up in the device class.
 */
static int
nvga_unit_of_gpu(uint32_t gpu_id)
{
	int i, max;

	if (nvidia_devclass == NULL)
		return (-1);
	max = devclass_get_maxunit(nvidia_devclass);
	for (i = 0; i <= max; i++) {
		struct nvidia_softc *sc;

		sc = devclass_get_softc(nvidia_devclass, i);
		if (sc == NULL || sc->nv_state == NULL)
			continue;
		if (sc->nv_state->gpu_id == gpu_id)
			return (device_get_unit(sc->dev));
	}
	return (-1);
}

/*
 * nvga_decide_locked - may this credential use this GPU unit?
 *
 * The answer is NVGA_ALLOW when it may, and the reason it may not
 * otherwise.  The lock is held: the credential is read under it, so a
 * client that detaches cannot free it while it is read.
 */
static int
nvga_decide_locked(int unit, const struct ucred *cred)
{
	struct nvga_cred facts;

	nvga_cred_snapshot(cred, &facts);
	return (nvga_may_use(&facts, unit, &nvga_rules));
}

static int
nvga_decide(int unit, const struct ucred *cred)
{
	int decision;

	mtx_lock(&nvga_mtx);
	decision = nvga_decide_locked(unit, cred);
	mtx_unlock(&nvga_mtx);
	return (decision);
}

/*
 * nvga_own_thread - is the caller a thread of the driver or of the
 * kernel, and not a user's?
 *
 * A thread without a credential is one.  A thread of a system process is
 * one too: it carries the credential of the host root, and that is not the
 * credential of whoever the work is for.
 *
 * Review-open (Track #2374): memory the RM allocates for a user from one of
 * its own kernel threads lands here, and is charged to the host total only,
 * not to the user or to rctl(8).  Which RM allocations run in such a
 * thread cannot be told without a run on hardware; it is audited there.
 */
static int
nvga_own_thread(const struct ucred *cred)
{
	return (cred == NULL || (curproc->p_flag & P_SYSTEM) != 0);
}

/*
 * nvga_clients_decide - the question of the RM, about the clients of the
 * GPU: every one of them must be allowed.
 */
static int
nvga_clients_decide(int unit)
{
	int j, decision, held = 0;

	if (unit < 0 || unit >= NVGA_MAX_UNITS)
		return (NVGA_DENY_NOCRED);
	mtx_lock(&nvga_mtx);
	decision = NVGA_ALLOW;
	for (j = 0; j < NVGA_MAX_CLIENTS && decision == NVGA_ALLOW; j++) {
		if (nvga_clients[unit][j].owner == NULL)
			continue;
		held++;
		decision = nvga_decide_locked(unit, nvga_clients[unit][j].cred);
	}
	mtx_unlock(&nvga_mtx);
	return (held == 0 ? NVGA_DENY_NOCRED : decision);
}

/*
 * nvga_may_use_unit - may the caller, or the clients of this GPU unit
 * when the caller is the driver's own thread, use it?
 *
 * The credential is the one of the calling thread when it is a user's: the
 * check runs where the caller asks for the GPU.  The RM asks its own
 * question from its own threads, where there is no user: the question is
 * then about the clients that hold the GPU, all of them.  A question with
 * no one behind it is refused: the check fails closed.
 */
int
nvga_may_use_unit(int unit)
{
	const struct ucred *cred = curthread->td_ucred;

	if (unit == NVGA_UNIT_CONTROL)
		return (NVGA_ALLOW);	/* the control device is not a GPU */
	if (unit < 0)
		return (NVGA_DENY_NO_UNIT);	/* a device with no unit: refused */
	if (!nvga_ready)
		return (NVGA_DENY_NOCRED);
	if (nvga_own_thread(cred))
		return (nvga_clients_decide(unit));
	return (nvga_decide(unit, cred));
}

/*
 * nvga_log_ok - may one more line go to the kernel's log?
 *
 * A caller that loops over a refusal must not flood the log: the lines are
 * limited, and the refusals are counted whether or not the line is written.
 */
static int
nvga_log_ok(void)
{
	return (ppsratecheck(&nvga_log_last, &nvga_log_count, NVGA_LOG_PPS));
}

/*
 * nvga_client_set - this owner holds this GPU with this credential.
 *
 * The credential of the client that attached the GPU is kept, so that the
 * RM's own question is answered about the clients and not about the thread
 * that asks it.  An owner holds a GPU once: a second attach of the same GPU
 * by the same owner changes nothing, so one detach gives it back.  0, or
 * EBUSY when the GPU holds as many clients as it can.
 */
static int
nvga_client_set(int unit, uint32_t gpu_id, const void *owner, struct ucred *cred)
{
	struct ucred *held;
	int j, free_slot = -1, done = 0, held_already = 0, held_now = 0, limit;

	if (unit < 0 || unit >= NVGA_MAX_UNITS || owner == NULL)
		return (EINVAL);
	held = crhold(cred);
	mtx_lock(&nvga_mtx);
	for (j = 0; j < NVGA_MAX_CLIENTS; j++) {
		if (nvga_clients[unit][j].owner == owner)
			held_already = 1;
		else if (nvga_clients[unit][j].owner == NULL && free_slot < 0)
			free_slot = j;
		if (nvga_clients[unit][j].owner != NULL)
			held_now++;
	}
	limit = nvga_max_clients;
	if (!held_already && free_slot >= 0 && held_now < limit) {
		nvga_clients[unit][free_slot].owner = owner;
		nvga_clients[unit][free_slot].gpu_id = gpu_id;
		nvga_clients[unit][free_slot].cred = held;
		done = 1;
	}
	mtx_unlock(&nvga_mtx);
	if (!done)
		crfree(held);
	if (!done && !held_already) {
		if (nvga_log_ok())
			log(LOG_NOTICE, "nvidia: GPU %u holds %d clients (open "
			    "control nodes) and the limit is %d: close %d of "
			    "them and retry\n", gpu_id, held_now, limit,
			    held_now - limit + 1);
		return (EBUSY);
	}
	return (0);
}

/*
 * nvga_client_forget - this owner does not hold this GPU any more.
 *
 * The client detaches and its record, and its credential, are given back.
 * The record is found by the GPU id it was made with, and not by the
 * device table of the moment: a GPU that went away while it was held is
 * given back all the same.  An owner that does not hold the GPU (a stale
 * or forged detach) takes nothing from anyone.
 */
void
nvga_client_forget(uint32_t gpu_id, const void *owner)
{
	struct ucred *old = NULL;
	int unit, j;

	if (!nvga_ready || owner == NULL)
		return;
	mtx_lock(&nvga_mtx);
	for (unit = 0; unit < NVGA_MAX_UNITS && old == NULL; unit++) {
		for (j = 0; j < NVGA_MAX_CLIENTS && old == NULL; j++) {
			if (nvga_clients[unit][j].owner != owner ||
			    nvga_clients[unit][j].gpu_id != gpu_id)
				continue;
			old = nvga_clients[unit][j].cred;
			nvga_clients[unit][j].owner = NULL;
			nvga_clients[unit][j].cred = NULL;
		}
	}
	mtx_unlock(&nvga_mtx);
	if (old != NULL)
		crfree(old);
}

/*
 * nvga_denied - count a refused attach.
 */
static void
nvga_denied(void)
{
	mtx_lock(&nvga_mtx);
	nvga_denied_attaches++;
	mtx_unlock(&nvga_mtx);
}

/*
 * nvga_errno - the error the caller gets for the reason it was refused.
 *
 * The reasons are told apart, so that the client knows what to do: a
 * credential that is not in the group of the nodes has no right to open
 * them (EACCES), a jail that was not granted the GPU is refused by the
 * rule of the administrator (EPERM), and a GPU that is not there is not a
 * device at all (ENODEV).
 */
static int
nvga_errno(int decision)
{
	switch (decision) {
	case NVGA_DENY_GROUP:
		return (EACCES);
	case NVGA_DENY_NO_UNIT:
		return (ENODEV);
	case NVGA_DENY_JAIL:
	case NVGA_DENY_NOCRED:
	default:
		return (EPERM);
	}
}

/*
 * nvga_check_attach - may the caller attach this RM GPU?
 *
 * 0 when it may, the error of the reason when it may not.  A GPU that
 * cannot be found is refused too: without the unit there is no right to
 * prove, and the check fails closed.  A caller without a credential is
 * refused as well: the check is about the right of a user, and there is no
 * user behind it.  The owner is the open file of the caller: it gives the
 * GPU back with nvga_client_forget().
 */
int
nvga_check_attach(uint32_t gpu_id, const void *owner)
{
	struct ucred *cred = curthread->td_ucred;
	int unit, decision, error;

	if (!nvga_ready)
		return (EPERM);
	unit = nvga_unit_of_gpu(gpu_id);
	if (unit < 0) {
		nvga_denied();
		return (ENODEV);
	}
	if (nvga_own_thread(cred)) {
		nvga_denied();
		return (EPERM);
	}
	decision = nvga_decide(unit, cred);
	if (decision != NVGA_ALLOW) {
		nvga_denied();
		return (nvga_errno(decision));
	}
	error = nvga_client_set(unit, gpu_id, owner, cred);
	if (error != 0)
		nvga_denied();
	return (error);
}

/*
 * nvga_rctl_available - the number of bytes the rule of rctl(8) still lets
 * the process of the caller keep.
 *
 * The rule is the kernel's own (rctl -r user:... memorylocked:deny=...),
 * and it is asked for the process of the caller, so a rule on the uid or
 * on the jail applies.  The kernel's answer takes the memory the subject
 * holds into account, so a process that has already locked a gigabyte of
 * memory is refused the gigabyte it asks for: the rule is about the
 * memory the subject holds, not about the memory of the GPU alone.
 */
static uint64_t
nvga_rctl_available(void)
{
#ifdef RACCT
	uint64_t avail;

	if (curproc == NULL)
		return (NVGA_RCTL_NO_RULE);
	avail = racct_get_available(curproc, RACCT_MEMLOCK);
	if (avail >= INT64_MAX)
		return (NVGA_RCTL_NO_RULE);	/* no rule names the resource */
	return (avail);
#else
	/* no kernel accounting in this build: there is no rule to ask */
	return (NVGA_RCTL_NO_RULE);
#endif
}

/*
 * nvga_refuse_name - the name of the reason a request was refused.
 */
static const char *
nvga_refuse_name(int reason)
{
	switch (reason) {
	case NVGA_REFUSE_USER:
		return ("the limit of one user (hw.nvidia.gpu_wired_limit)");
	case NVGA_REFUSE_JAIL:
		return ("the limit of one jail (hw.nvidia.gpu_wired_limit)");
	case NVGA_REFUSE_HOST:
		return ("the limit of the whole host (hw.nvidia.gpu_wired_total_limit)");
	case NVGA_REFUSE_RCTL:
		return ("the rule of rctl(8) on memorylocked");
	case NVGA_REFUSE_SIZE:
		return ("the size of the request does not fit");
	case NVGA_REFUSE_TABLE:
		return ("the table of the totals is full (ask the administrator)");
	default:
		return ("no reason");
	}
}

/*
 * nvga_wired_refuse - refuse an allocation, count it, and say why.
 *
 * Every allocation that is refused is counted, whatever the reason is, so
 * that the counter means what it says.  The reason is written to the
 * kernel's log, so that the client that sees only "no memory" can find
 * out which limit refused it.
 */
static int
nvga_wired_refuse(int reason, int system, uint32_t uid, int jail_id,
    uint64_t bytes)
{
	char where[24];

	mtx_lock(&nvga_mtx);
	nvga_refused_allocs++;
	mtx_unlock(&nvga_mtx);
	/* a client that loops over a limit must not flood the log */
	if (!nvga_log_ok())
		return (ENOMEM);
	if (system) {
		snprintf(where, sizeof(where), "the driver's own work");
		log(LOG_NOTICE, "nvidia: the GPU wired memory of %llu bytes was "
		    "refused for %s: %s\n", (unsigned long long)bytes, where,
		    nvga_refuse_name(reason));
		return (ENOMEM);
	}
	if (jail_id >= 0)
		snprintf(where, sizeof(where), "jail %d", jail_id);
	else
		snprintf(where, sizeof(where), "no jail");
	log(LOG_NOTICE, "nvidia: the GPU wired memory of %llu bytes was refused for "
	    "real uid %u (%s): %s\n", (unsigned long long)bytes, uid, where,
	    nvga_refuse_name(reason));
	return (ENOMEM);
}

/*
 * nvga_wired_totals - the totals that apply to this allocation: the uid's
 * own, the jail's own and the host's.
 *
 * The slots are looked up and not created: a slot is taken when the
 * charge is accepted, so a refused allocation leaves no slot behind.
 */
static void
nvga_wired_totals(uint32_t uid, int jail_id, uint64_t *cred_total,
    uint64_t *jail_total, uint64_t *total)
{
	int slot;

	slot = nvga_counter_find(nvga_uid_totals, NVGA_UID_SLOTS, uid, 0);
	*cred_total = (slot >= 0) ? nvga_uid_totals[slot].bytes : 0;
	*jail_total = 0;
	if (jail_id >= 0) {
		slot = nvga_counter_find(nvga_jail_totals, NVGA_UID_SLOTS,
		    (uint32_t)jail_id, 0);
		if (slot >= 0)
			*jail_total = nvga_jail_totals[slot].bytes;
	}
	*total = nvga_wired_total;
}

/*
 * nvga_charge_take_locked - put a charge that was accepted in its slots.
 *
 * The record is filled in by the caller (the owner of the memory, the
 * bytes, the credential, the uid and the jail); the slots of the uid and
 * of the jail are taken here, the totals are raised and the record is
 * linked.  The driver's own charge (system) is in no user's slot and no
 * jail's: only the host total counts it.  -1 when a table is full: nothing
 * is changed then and the caller refuses the charge.  The lock is held.
 */
static int
nvga_charge_take_locked(struct nvga_charge *ch, int system, void *private)
{
	int slot = 0, jslot = -1;

	if (!system) {
		slot = nvga_counter_find(nvga_uid_totals, NVGA_UID_SLOTS,
		    ch->uid, 1);
		if (ch->jail_id >= 0)
			jslot = nvga_counter_find(nvga_jail_totals,
			    NVGA_UID_SLOTS, (uint32_t)ch->jail_id, 1);
		if (slot < 0 || (ch->jail_id >= 0 && jslot < 0)) {
			/* nothing is kept: a slot made for this charge goes back */
			if (slot >= 0)
				nvga_counter_release(nvga_uid_totals, slot);
			if (jslot >= 0)
				nvga_counter_release(nvga_jail_totals, jslot);
			return (-1);
		}
		nvga_uid_totals[slot].bytes += ch->bytes;
		if (jslot >= 0)
			nvga_jail_totals[jslot].bytes += ch->bytes;
	}
	ch->private = private;
	ch->system = system;
	ch->next = nvga_charges;
	nvga_charges = ch;
	nvga_wired_total += ch->bytes;
	return (0);
}

/*
 * nvga_wired_alloc - charge this many bytes of wired GPU memory to the
 * calling credential.
 *
 * 0 when the memory may be handed out, ENOMEM when it may not: the caller
 * must then give the memory back and fail the allocation.  The bytes are
 * charged to the uid, and to the jail when the caller is in one, and they
 * are charged to the kernel's racct containers too, so the uid and the jail
 * see the wired memory of the GPU in the kernel's own accounting.
 *
 * A thread of the kernel has no credential: its memory is the driver's own
 * work, so a user's limit does not hold it (the host's own limit does).
 */
int
nvga_wired_alloc(uint64_t count, uint64_t page_size, void *private)
{
	struct ucred *cred = curthread->td_ucred;
	struct nvga_cred facts;
	struct nvga_limits limits;
	struct nvga_charge *ch;
	uint64_t bytes, cred_total, jail_total, total;
	uint32_t uid;
	int jail_id, refused, system;

	if (count == 0 || page_size == 0)
		return (0);
	if (!nvga_ready)
		return (ENOMEM);
	/* the driver's own work is charged to the system, not to a user */
	system = nvga_own_thread(cred);
	if (system)
		cred = NULL;
	nvga_cred_snapshot(cred, &facts);
	uid = facts.ruid;
	jail_id = facts.jail_id;
	if (count > UINT64_MAX / page_size)
		return (nvga_wired_refuse(NVGA_REFUSE_SIZE, system, uid,
		    jail_id, UINT64_MAX));
	bytes = count * page_size;

	/*
	 * The rctl answer is asked for before the lock is taken: the
	 * kernel's racct lock is never taken under ours.
	 *
	 * Review-open (Track #2374): the rctl rule is therefore tested before
	 * the charge is made, and not in one step with it, so parallel
	 * allocations of one subject can each pass the test and overshoot a
	 * memorylocked rule by up to the number of allocations in flight times
	 * the size asked.  The driver's own limits are tested and charged in
	 * one section and are exact.  The kernel call that charges a
	 * credential (racct_add_cred) does not test the rule, and the one that
	 * tests it (racct_add) charges a process, whose charge the kernel
	 * takes back when the process exits while the GPU memory is still
	 * held, so neither is an atomic reserve for this charge.
	 */
	limits.rctl_available = nvga_rctl_available();
	limits.per_credential = 0;
	limits.total = 0;

	/*
	 * The record of the charge is taken before the lock: an allocation
	 * that can wait sleeps, and a thread that sleeps while it holds a
	 * mutex panics the kernel.  The record is freed again (outside the
	 * lock) when the charge is refused.
	 */
	ch = malloc(sizeof(*ch), M_NVIDIA, M_WAITOK);	/* M_WAITOK does not fail */

	mtx_lock(&nvga_mtx);
	nvga_wired_totals(uid, jail_id, &cred_total, &jail_total, &total);
	limits.per_credential = nvga_wired_limit;
	limits.total = nvga_wired_total_limit;
	if (system) {
		/*
		 * A thread of the kernel: the driver's own work, not a
		 * user's.  A user's limit must not refuse it, or the system
		 * would stop working when a user is at their limit.  The
		 * host's own limit still holds it, and the total of the host
		 * counts it; the total of no user does, root's included.
		 */
		limits.per_credential = 0;
		limits.rctl_available = NVGA_RCTL_NO_RULE;
	}
	refused = nvga_wired_refused_by(cred_total, jail_total, jail_id >= 0,
	    total, bytes, &limits);
	if (refused != NVGA_REFUSE_NONE) {
		mtx_unlock(&nvga_mtx);
		free(ch, M_NVIDIA);
		return (nvga_wired_refuse(refused, system, uid, jail_id,
		    bytes));
	}
	ch->bytes = bytes;
	ch->cred = NULL;
	ch->uid = uid;
	ch->jail_id = jail_id;

	/* the charge is accepted: the slots are taken now */
	if (nvga_charge_take_locked(ch, system, private) != 0) {
		mtx_unlock(&nvga_mtx);
		free(ch, M_NVIDIA);
		return (nvga_wired_refuse(NVGA_REFUSE_TABLE, system, uid,
		    jail_id, bytes));
	}
	ch->cred = (cred != NULL) ? crhold(cred) : NULL;
	mtx_unlock(&nvga_mtx);

	/* the kernel's own accounting: the uid and the jail see the memory */
#ifdef RACCT
	if (cred != NULL)
		racct_add_cred(cred, RACCT_MEMLOCK, bytes);
#endif
	return (0);
}

/*
 * nvga_wired_free - give the wired memory back.
 *
 * The charge is taken off the uid, off the jail and off the host's total,
 * and the kernel's racct containers are credited with the same bytes.  A
 * memory that was never charged (a charge that failed, an allocation that
 * the RM gave back) changes nothing.
 *
 * A uid that holds nothing any more gives its slot back: the table of the
 * totals must not fill up with the uids that have held memory once.
 */
void
nvga_wired_free(void *private)
{
	struct nvga_charge *ch, **pp;
	struct ucred *cred;
	uint64_t bytes;
	int slot;

	if (!nvga_ready)
		return;
	mtx_lock(&nvga_mtx);
	pp = &nvga_charges;
	ch = NULL;
	while ((ch = *pp) != NULL) {
		if (ch->private == private) {
			*pp = ch->next;
			break;
		}
		pp = &ch->next;
	}
	if (ch == NULL) {
		mtx_unlock(&nvga_mtx);
		return;
	}
	bytes = ch->bytes;
	if (!ch->system) {
		slot = nvga_counter_find(nvga_uid_totals, NVGA_UID_SLOTS,
		    ch->uid, 0);
		if (slot >= 0 && nvga_uid_totals[slot].bytes >= bytes)
			nvga_uid_totals[slot].bytes -= bytes;
		nvga_counter_release(nvga_uid_totals, slot);
	}
	if (!ch->system && ch->jail_id >= 0) {
		slot = nvga_counter_find(nvga_jail_totals, NVGA_UID_SLOTS,
		    (uint32_t)ch->jail_id, 0);
		if (slot >= 0 && nvga_jail_totals[slot].bytes >= bytes)
			nvga_jail_totals[slot].bytes -= bytes;
		nvga_counter_release(nvga_jail_totals, slot);
	}
	if (nvga_wired_total >= bytes)
		nvga_wired_total -= bytes;
	cred = ch->cred;
	mtx_unlock(&nvga_mtx);

	/* the record is freed with the lock dropped */
	free(ch, M_NVIDIA);

	if (cred != NULL) {
#ifdef RACCT
		racct_sub_cred(cred, RACCT_MEMLOCK, bytes);
#endif
		crfree(cred);
	}
}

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

/*
 * nvga_sysctl_jails - the jail grants, in the string form the policy reads:
 * "3:0" grants unit 0 to jail 3, "3:0,1" grants units 0 and 1, "3:all"
 * grants every unit.  A string that does not parse is refused whole: the
 * grants in force stay the ones that were there.
 *
 * The buffer is taken from the kernel's memory, not from the stack: the
 * form of the grants is longer than a page, and a read must bring all of
 * it, or a read followed by a write would drop the grants that did not
 * fit.
 */
static int
nvga_sysctl_jails(SYSCTL_HANDLER_ARGS)
{
	char *buf;
	struct nvga_rules parsed;
	int error, j;
	size_t len, newlen;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	buf = malloc(NVGA_FMT_SIZE, M_NVIDIA, M_WAITOK);
	if (buf == NULL)
		return (ENOMEM);
	len = (size_t)nvga_jails_format(buf, NVGA_FMT_SIZE);
	error = SYSCTL_OUT(req, buf, len + 1);
	if (error != 0 || req->newptr == NULL) {
		free(buf, M_NVIDIA);
		return (error);
	}

	if (req->newidx > req->newlen) {		/* no length to read */
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	newlen = req->newlen - req->newidx;
	if (newlen >= NVGA_FMT_SIZE) {
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	memset(buf, 0, NVGA_FMT_SIZE);
	error = SYSCTL_IN(req, buf, newlen);
	if (error != 0) {
		free(buf, M_NVIDIA);
		return (error);
	}
	buf[newlen] = '\0';

	error = nvga_sysctl_write_allowed();
	if (error != 0) {
		free(buf, M_NVIDIA);
		return (error);
	}

	mtx_lock(&nvga_mtx);
	parsed = nvga_rules;
	mtx_unlock(&nvga_mtx);
	if (nvga_parse_jails(buf, &parsed) != 0) {
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	/*
	 * Each grant is bound to the jail that is running now with that id,
	 * and to no other jail that takes the id later.  A jail that is not
	 * running leaves its grant bound to nothing: it applies to nobody.
	 */
	for (j = 0; j < parsed.njails; j++) {
		error = nvga_jail_stamp(parsed.jails[j].jail_id,
		    &parsed.jails[j].gen);
		if (error != 0) {
			free(buf, M_NVIDIA);
			return (error);
		}
	}
	mtx_lock(&nvga_mtx);
	nvga_rules = parsed;
	mtx_unlock(&nvga_mtx);
	free(buf, M_NVIDIA);
	return (0);
}

/*
 * nvga_sysctl_max_clients - how many clients (open control nodes) one GPU
 * holds at most.
 *
 * The accepted values are the whole numbers from NVGA_MIN_CLIENTS to
 * NVGA_MAX_CLIENTS (hw.nvidia.gpu_access_max_clients_values says so).  A
 * write of any other size, or of a value outside the range, is refused
 * whole and changes nothing.  A lower limit does not detach the clients
 * that are already there; it holds the next attach.
 */
static int
nvga_sysctl_max_clients(SYSCTL_HANDLER_ARGS)
{
	int value, error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	if (req->newptr == NULL) {
		mtx_lock(&nvga_mtx);
		value = nvga_max_clients;
		mtx_unlock(&nvga_mtx);
		return (SYSCTL_OUT(req, &value, sizeof(value)));
	}
	error = nvga_sysctl_write_allowed();
	if (error != 0)
		return (error);
	if (req->newlen - req->newidx != sizeof(value))
		return (EINVAL);
	error = SYSCTL_IN(req, &value, sizeof(value));
	if (error)
		return (error);
	if (!nvga_clients_limit_valid(value))
		return (EINVAL);
	mtx_lock(&nvga_mtx);
	nvga_max_clients = value;
	mtx_unlock(&nvga_mtx);
	return (0);
}

/*
 * nvga_sysctl_max_clients_values - the accepted values of the limit above,
 * as the text a person reads: "1-32".
 */
static int
nvga_sysctl_max_clients_values(SYSCTL_HANDLER_ARGS)
{
	char text[24];

	(void)oidp;
	(void)arg1;
	(void)arg2;
	snprintf(text, sizeof(text), "%d-%d", NVGA_MIN_CLIENTS, NVGA_MAX_CLIENTS);
	return (SYSCTL_OUT(req, text, strlen(text) + 1));
}

/*
 * nvga_sysctl_uids - the wired memory per uid and per jail, as text.
 */
static int
nvga_sysctl_uids(SYSCTL_HANDLER_ARGS)
{
	char *buf;
	int len, error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	buf = malloc(NVGA_FMT_SIZE, M_NVIDIA, M_WAITOK);
	if (buf == NULL)
		return (ENOMEM);
	len = nvga_uids_format(buf, NVGA_FMT_SIZE);
	error = SYSCTL_OUT(req, buf, (size_t)len + 1);
	free(buf, M_NVIDIA);
	return (error);
}

/*
 * nvga_sysctl_init - the state sysctls, under the hw.nvidia node.  The type
 * and the access of each are constants, as the kernel's macro needs them.
 */
#define	NVGA_SYSCTL(name, access, handler, fmt, desc)			\
	SYSCTL_ADD_PROC(ctx, SYSCTL_CHILDREN(parent), OID_AUTO, name,	\
	    (access) | CTLFLAG_DYN, NULL, 0, handler, fmt, desc)

void
nvga_sysctl_init(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent)
{
	NVGA_SYSCTL("gpu_access", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_access, "I",
	    "GPU access check: 1 when the check is in force");
	NVGA_SYSCTL("gpu_kernel_accounting", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_kernel_accounting, "I",
	    "1 when GPU wired memory is charged to the kernel's accounting "
	    "(RACCT: rctl(8) rules apply); 0 when this build has none");
	NVGA_SYSCTL("gpu_access_group", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_group, "I",
	    "The group that owns the RM device nodes");
	NVGA_SYSCTL("gpu_access_denied", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_denied, "L",
	    "The number of GPU attaches that were refused");
	NVGA_SYSCTL("gpu_access_jails", CTLTYPE_STRING | CTLFLAG_RW,
	    nvga_sysctl_jails, "A",
	    "The GPUs each jail may use, as jailid:unit[,unit] separated by ';'");
	NVGA_SYSCTL("gpu_access_max_clients", CTLTYPE_INT | CTLFLAG_RW,
	    nvga_sysctl_max_clients, "I",
	    "The clients (open control nodes) one GPU holds at most; the "
	    "accepted values are in gpu_access_max_clients_values");
	NVGA_SYSCTL("gpu_access_max_clients_values", CTLTYPE_STRING | CTLFLAG_RD,
	    nvga_sysctl_max_clients_values, "A",
	    "The accepted values of gpu_access_max_clients, as a range");
	NVGA_SYSCTL("gpu_wired_bytes", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_wired_bytes, "L",
	    "The wired memory of the GPU charged in total, in bytes; the "
	    "driver's own allocations are part of it");
	NVGA_SYSCTL("gpu_wired_limit", CTLTYPE_LONG | CTLFLAG_RW,
	    nvga_sysctl_wired_limit, "L",
	    "The wired memory of the GPU one user (or one jail) may hold, in "
	    "bytes; 0 is no limit");
	NVGA_SYSCTL("gpu_wired_total_limit", CTLTYPE_LONG | CTLFLAG_RW,
	    nvga_sysctl_wired_total_limit, "L",
	    "The wired memory of the GPU the whole host may hold, in bytes; "
	    "0 is no limit");
	NVGA_SYSCTL("gpu_wired_refused", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_wired_refused, "L",
	    "The number of GPU allocations that were refused");
	NVGA_SYSCTL("gpu_wired_uids", CTLTYPE_STRING | CTLFLAG_RD,
	    nvga_sysctl_uids, "A",
	    "The wired memory of the GPU per user and per jail, in bytes");
}
#undef	NVGA_SYSCTL

/*
 * nvga_sysctl_exit - the state is gone with the node.
 */
void
nvga_sysctl_exit(void)
{
	mtx_lock(&nvga_mtx);
	nvga_rules.njails = 0;
	mtx_unlock(&nvga_mtx);
}
