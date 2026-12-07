/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_check.inc - the jail stamps, the credential snapshot and the access decisions
 *
 * Part of nvga_glue.c: it is included there, inside the one translation
 * unit, so the state stays static and the module exports the same symbols.
 */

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
