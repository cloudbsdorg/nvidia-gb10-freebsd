/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed_gpu.c - the GPUs of a managed session: a client is added
 *   to it (the module is told, and the add is rolled back on a refusal) and
 *   removed from it, or released by the close of the client.  The session
 *   itself (open, close, references, messages) is nvrm_mem_managed.c.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_managed_priv.h"
#include "nvrm_uvm_abi.h"

nvrm_managed_gpu *
nvrm_managed_gpu_find(nvrm_managed *m, const nvrm_client *cl)
{
	nvrm_managed_gpu *g;

	for (g = m->gpus; g != NULL; g = g->next)
		if (g->cl == cl)
			return (g);
	return (NULL);
}

/* The first error of a sequence of steps that all run. */
void
nvrm_managed_keep_first(nvrm_managed *m, int *first, int rc)
{
	if (*first == NVRM_OK)
		*first = rc;
	/* the message of the first refusal of a close is kept as well: the
	 * later steps write their own */
	if (m->first == NVRM_OK && rc != NVRM_OK) {
		m->first = rc;
		memcpy(m->first_msg, m->errmsg, sizeof(m->first_msg));
	}
}

/*
 * Give back one GPU's registrations, newest first.  With force the steps all
 * run and the first error is the answer (the descriptors are closing
 * anyway); without it the first refusal stops the release and leaves the
 * GPU as far along as it got, so that a retry finishes the rest.
 */
int
nvrm_managed_gpu_release(nvrm_managed *m, nvrm_managed_gpu *g, int force)
{
	char d[NVRM_MANAGED_MSG];
	int rc = NVRM_OK, first = NVRM_OK, mine = nvrm_owner_is_me(&m->owner);

	d[0] = '\0';
	while (g->chans != NULL) {
		rc = nvrm_managed_chan_give(m, g, g->chans, force);
		nvrm_managed_keep_first(m, &first, rc);
		if (rc != NVRM_OK && !force)
			return (first);
	}
	if (g->state >= NVRM_MG_VASPACE && mine) {
		rc = m->ops->vaspace_unregister(m->b, &g->g, d, sizeof(d));
		if (rc != NVRM_OK)
			(void)nvrm_managed_step_fail(m, rc,
			    "UVM_UNREGISTER_GPU_VASPACE", d);
		nvrm_managed_keep_first(m, &first, rc);
		if (rc != NVRM_OK && !force)
			return (first);
	}
	g->state = g->state > NVRM_MG_GPU ? NVRM_MG_GPU : g->state;
	if (g->state >= NVRM_MG_GPU && mine) {
		rc = m->ops->gpu_unregister(m->b, &g->g, d, sizeof(d));
		if (rc != NVRM_OK)
			(void)nvrm_managed_step_fail(m, rc,
			    "UVM_UNREGISTER_GPU", d);
		nvrm_managed_keep_first(m, &first, rc);
		if (rc != NVRM_OK && !force)
			return (first);
	}
	g->state = NVRM_MG_NEW;
	return (first);
}

/* The release after a failed addition.  When it fails too, the message of
 * the session tells both failures and what is left to do: the code the call
 * returns is that of the first. */
static int
gpu_add_rollback(nvrm_managed *m, nvrm_managed_gpu *g)
{
	char first[NVRM_MANAGED_MSG];
	int rc;

	memcpy(first, m->errmsg, sizeof(first));
	rc = nvrm_managed_gpu_release(m, g, 0);
	if (rc != NVRM_OK) {
		char second[NVRM_MANAGED_MSG];

		memcpy(second, m->errmsg, sizeof(second));
		/* the message holds 160 bytes: each failure is cut to a
		 * share of them, so that both and the way out are there */
		(void)snprintf(m->errmsg, sizeof(m->errmsg), "%.64s; rollback "
		    "failed too, call nvrm_managed_gpu_remove(): %.38s", first,
		    second);
	}
	return (rc);
}

/* What a GPU's addition must satisfy before anything is taken; m's lock is
 * held. */
static int
gpu_add_check(nvrm_managed *m, nvrm_client *cl,
    const nvrm_managed_gpu_params *p)
{
	if (p == NULL)
		return (nvrm_managed_fail(m, NVRM_E_INVAL, "a GPU needs its "
		    "parameters"));
	if (!nvrm_owner_is_me(&m->owner) || !nvrm_owner_is_me(&cl->owner))
		return (nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session and the client"));
	if (!nvrm_size_ok(p->size, sizeof(*p)) || p->flags != 0)
		return (nvrm_managed_fail(m, NVRM_E_INVAL, "nvrm_managed_gpu_"
		    "params has the wrong size or an unknown flag"));
	if (cl->mops->uvm != m->ops)
		return (nvrm_managed_fail(m, NVRM_E_INVAL, "the client uses "
		    "another backend than the session"));
	if (m->ngpus >= NVRM_MAX_GPUS)
		return (nvrm_managed_fail(m, NVRM_E_RANGE, "the session holds "
		    "%u GPUs already", m->ngpus));
	if (p->chan != NULL && p->chan->cl != cl)
		return (nvrm_managed_fail(m, NVRM_E_INVAL, "the channel is of "
		    "another client"));
	return (NVRM_OK);
}

int
nvrm_managed_gpu_add(nvrm_managed *m, nvrm_client *cl,
    const nvrm_managed_gpu_params *p)
{
	nvrm_managed_gpu *g;
	char d[NVRM_MANAGED_MSG];
	int rc, claimed;

	if (!nvrm_managed_enter(m))
		return (NVRM_E_INVAL);
	m->errmsg[0] = '\0';
	rc = nvrm_client_is_live(cl) ? gpu_add_check(m, cl, p) :
	    nvrm_managed_fail(m, NVRM_E_INVAL, "the client is not a live client");
	if (rc != NVRM_OK)
		goto out;
	/* the client joins one session: the claim is made under its lock, so
	 * two sessions cannot both have it */
	lock_client(cl);
	claimed = __atomic_load_n(&cl->managed, __ATOMIC_ACQUIRE) == NULL;
	if (claimed)
		__atomic_store_n(&cl->managed, m, __ATOMIC_RELEASE);
	unlock_client(cl);
	if (!claimed) {
		rc = nvrm_managed_fail(m, NVRM_E_BUSY, "the client is in a "
		    "session already");
		goto out;
	}
	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		rc = nvrm_managed_fail(m, NVRM_E_NOMEM, "out of memory");
		goto unclaim;
	}
	g->cl = cl;
	g->g.bc = cl->bc;
	d[0] = '\0';
	/* locked: it may make a subdevice, as the first channel does */
	lock_client(cl);
	rc = m->ops->gpu_uuid(cl->bc, g->g.uuid, d, sizeof(d));
	unlock_client(cl);
	if (rc != NVRM_OK) {
		rc = nvrm_managed_step_fail(m, rc, "the GPU's UUID", d);
		goto freeg;
	}
	for (nvrm_managed_gpu *o = m->gpus; o != NULL; o = o->next)
		if (memcmp(o->g.uuid, g->g.uuid, sizeof(g->g.uuid)) == 0) {
			rc = nvrm_managed_fail(m, NVRM_E_BUSY, "that GPU is "
			    "registered already");
			goto freeg;
		}
	rc = nvrm_managed_ranges_adopt(m, cl);
	if (rc != NVRM_OK)
		goto freeg;
	rc = nvrm_managed_gpu_steps(m, g, p->chan);
	/* Keep a partially registered GPU reachable for gpu_remove if
	 * rollback itself fails. It cannot accept new work. */
	if (rc != NVRM_OK && gpu_add_rollback(m, g) == NVRM_OK) {
		nvrm_managed_ranges_drop_client(m, cl);
		goto freeg;
	}
	g->next = m->gpus;
	m->gpus = g;
	m->ngpus++;
	goto out;
freeg:
	free(g);
unclaim:
	lock_client(cl);
	__atomic_store_n(&cl->managed, NULL, __ATOMIC_RELEASE);
	unlock_client(cl);
out:
	nvrm_managed_leave(m);
	return (rc);
}

/* Take a GPU out of the session (m's lock held): its ranges stay.  An
 * explicit removal that the module refuses leaves the GPU in, as far along
 * as it got; a forced one (the session or the client is closing) always
 * completes and answers with the first error. */
int
nvrm_managed_gpu_remove_locked(nvrm_managed *m, nvrm_managed_gpu *g, int force)
{
	nvrm_managed_gpu **pp;
	nvrm_client *cl = g->cl;
	int rc;

	rc = nvrm_managed_gpu_release(m, g, force);
	if (rc != NVRM_OK && !force)
		return (rc);
	nvrm_managed_ranges_drop_client(m, cl);
	for (pp = &m->gpus; *pp != g; pp = &(*pp)->next)
		;
	*pp = g->next;
	m->ngpus--;
	lock_client(cl);
	__atomic_store_n(&cl->managed, NULL, __ATOMIC_RELEASE);
	unlock_client(cl);
	free(g);
	return (rc);
}

int
nvrm_managed_gpu_remove(nvrm_managed *m, nvrm_client *cl)
{
	nvrm_managed_gpu *g;
	int rc, live;

	if (!nvrm_managed_enter(m))
		return (NVRM_E_INVAL);
	m->errmsg[0] = '\0';
	live = nvrm_client_is_live(cl);
	g = live ? nvrm_managed_gpu_find(m, cl) : NULL;
	if (!live)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the client is not a "
		    "live client");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else if (g == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the client is not "
		    "in the session");
	else
		rc = nvrm_managed_drain_gpu(m, g);
	if (rc == NVRM_OK)
		rc = nvrm_managed_gpu_remove_locked(m, g, 0);
	nvrm_managed_leave(m);
	return (rc);
}

/* The client is closing: it leaves the session before its channels and its
 * RM handles go.  A close cannot be refused: the channels are given up (the
 * kernel stops what still runs on them) after one try at a drain. */
void
nvrm_managed_client_release(nvrm_client *cl)
{
	nvrm_managed *m = __atomic_load_n(&cl->managed, __ATOMIC_ACQUIRE);
	nvrm_managed_gpu *g;

	if (m == NULL || !nvrm_managed_acquire(m))
		return;
	(void)pthread_mutex_lock(&m->lock);
	m->errmsg[0] = '\0';
	/* what was read before the lock may be gone: a removal or a failed
	 * addition in between leaves nothing to release */
	g = nvrm_managed_gpu_find(m, cl);
	if (g != NULL) {
		(void)nvrm_managed_drain_gpu(m, g);
		(void)nvrm_managed_gpu_remove_locked(m, g, 1);
	}
	/* a refusal of the module cannot be returned: it is in errmsg */
	nvrm_managed_leave(m);
}
