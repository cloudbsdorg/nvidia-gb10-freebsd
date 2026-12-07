/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_wired.inc - the wired memory accounting: charge, refuse, release
 *
 * Part of nvga_glue.c: it is included there, inside the one translation
 * unit, so the state stays static and the module exports the same symbols.
 */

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
