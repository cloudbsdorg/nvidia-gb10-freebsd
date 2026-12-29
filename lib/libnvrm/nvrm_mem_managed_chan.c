/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed_chan.c - the channels registered in a managed session:
 *   register, unregister, the release when a channel is destroyed, and the
 *   drain of their work.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_chan_priv.h"
#include "nvrm_managed_priv.h"

/* Unlink and free a channel record. */
static void
chan_drop(nvrm_managed *m, nvrm_managed_gpu *g, nvrm_managed_chan *c)
{
	nvrm_managed_chan **pp;

	if (c->held) {
		nvrm_chan_unhold(c->ch);
		m->nheld--;
	}
	for (pp = &g->chans; *pp != c; pp = &(*pp)->next)
		;
	*pp = c->next;
	g->nchans--;
	__atomic_store_n(&c->ch->managed, NULL, __ATOMIC_RELEASE);
	free(c);
}

/* Give one channel back; a refused unregistration is the caller's error and
 * the record stays unless force says the descriptors are closing anyway. */
int
nvrm_managed_chan_give(nvrm_managed *m, nvrm_managed_gpu *g, nvrm_managed_chan *c,
    int force)
{
	char d[NVRM_MANAGED_MSG];
	int rc = NVRM_OK;

	d[0] = '\0';
	if (nvrm_owner_is_me(&m->owner))
		rc = m->ops->chan_unregister(m->b, &g->g, &c->uc, d, sizeof(d));
	if (rc != NVRM_OK)
		(void)nvrm_managed_step_fail(m, rc,
		    "UVM_UNREGISTER_CHANNEL", d);
	if (rc == NVRM_OK || force) {
		chan_drop(m, g, c);
		m->nchans--;
	}
	return (rc);
}

/* Register a channel of the GPU, with the bounds of the memory it owns. */
int
nvrm_managed_chan_add(nvrm_managed *m, nvrm_managed_gpu *g, nvrm_chan *ch)
{
	nvrm_managed_chan *c;
	char d[NVRM_MANAGED_MSG];
	nvrm_client *cl = g->cl;
	uint64_t len = NVRM_CHAN_BYTES(ch->entries);
	int rc;

	if (__atomic_load_n(&ch->managed, __ATOMIC_ACQUIRE) != NULL)
		return (nvrm_managed_fail(m, NVRM_E_BUSY, "the channel is "
		    "registered already"));
	if (ch->ring_va == 0 || ch->ring_va < cl->va_base ||
	    ch->ring_va > UINT64_MAX - len || ch->ring_va + len > cl->va_end)
		return (nvrm_managed_fail(m, NVRM_E_RANGE, "the channel's "
		    "memory does not lie in the VA space of its GPU"));
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL)
		return (nvrm_managed_fail(m, NVRM_E_NOMEM, "out of memory"));
	c->ch = ch;
	c->uc = (nvrm_uvm_chan){ .b = ch->b, .base = ch->ring_va,
	    .length = len };
	d[0] = '\0';
	rc = m->ops->chan_register(m->b, &g->g, &c->uc, d, sizeof(d));
	if (rc != NVRM_OK) {
		free(c);
		return (nvrm_managed_step_fail(m, rc,
		    "UVM_REGISTER_CHANNEL", d));
	}
	c->next = g->chans;
	g->chans = c;
	g->nchans++;
	m->nchans++;
	__atomic_store_n(&ch->managed, m, __ATOMIC_RELEASE);
	return (NVRM_OK);
}

int
nvrm_managed_chan_register(nvrm_managed *m, nvrm_chan *ch)
{
	nvrm_managed_gpu *g;
	int rc;

	if (!nvrm_managed_enter(m))
		return (NVRM_E_INVAL);
	m->errmsg[0] = '\0';
	g = ch != NULL ? nvrm_managed_gpu_find(m, ch->cl) : NULL;
	if (ch == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "a channel is "
		    "needed");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else if (g == NULL || g->state != NVRM_MG_READY)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the channel's "
		    "client is not ready in the session");
	else
		rc = nvrm_managed_chan_add(m, g, ch);
	nvrm_managed_leave(m);
	return (rc);
}

/* The record of a channel registered in the session, and its GPU's. */
static nvrm_managed_chan *
chan_find(nvrm_managed *m, nvrm_chan *ch, nvrm_managed_gpu **gp)
{
	nvrm_managed_chan *c;

	*gp = nvrm_managed_gpu_find(m, ch->cl);
	if (*gp == NULL)
		return (NULL);
	for (c = (*gp)->chans; c != NULL && c->ch != ch; c = c->next)
		;
	return (c);
}

/* Wait for the work of one registered channel to finish: the GPU must not
 * run while its memory is unmapped.  A channel that is dead is not waited
 * for.  A wait that does not end in the point (it ran out of time, or the
 * channel died while it waited) is not a drain: the session stays as it was,
 * and a retry finds a dead channel and goes on. */
static int
drain_chan(nvrm_managed *m, nvrm_managed_chan *c)
{
	nvrm_chan_status st;

	memset(&st, 0, sizeof(st));
	if (!c->held) {
		/* from here no submit is taken until the call that drains
		 * is over: the point read is the last one */
		if (!nvrm_chan_hold(c->ch, &st.submitted))
			return (NVRM_OK);
		c->held = 1;
		m->nheld++;
	} else {
		(void)nvrm_chan_status_get(c->ch, &st);
		if (st.state != NVRM_CHAN_ALIVE)
			return (NVRM_OK);
	}
	if (nvrm_chan_wait(c->ch, st.submitted, 0) != NVRM_OK)
		return (nvrm_managed_fail(m, NVRM_E_BUSY, "a registered "
		    "channel did not drain: wait for its work to finish, or "
		    "stop it, and try again"));
	return (NVRM_OK);
}

int
nvrm_managed_chan_unregister(nvrm_managed *m, nvrm_chan *ch)
{
	nvrm_managed_gpu *g = NULL;
	nvrm_managed_chan *c;
	int rc;

	if (!nvrm_managed_enter(m))
		return (NVRM_E_INVAL);
	m->errmsg[0] = '\0';
	c = ch != NULL ? chan_find(m, ch, &g) : NULL;
	if (ch == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "a channel is "
		    "needed");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else if (c == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the channel is not "
		    "registered in the session");
	else {
		/* the module stops looking at the channel's memory only
		 * once the GPU has finished with it */
		rc = drain_chan(m, c);
		if (rc == NVRM_OK)
			rc = nvrm_managed_chan_give(m, g, c, 0);
	}
	nvrm_managed_leave(m);
	return (rc);
}

/* The channel is being destroyed: it leaves the session first.  A channel
 * that has a session is registered in it: the session clears the pointer of
 * every channel it lets go. */
int
nvrm_managed_chan_release(nvrm_chan *ch)
{
	nvrm_managed *m = __atomic_load_n(&ch->managed, __ATOMIC_ACQUIRE);
	nvrm_managed_gpu *g;
	nvrm_managed_chan *c;

	int rc = NVRM_OK;

	if (m == NULL || !nvrm_managed_enter(m))
		return (NVRM_OK);
	m->errmsg[0] = '\0';
	c = chan_find(m, ch, &g);
	if (c != NULL) {
		if (nvrm_owner_is_me(&m->owner))
			rc = drain_chan(m, c);
		if (rc == NVRM_OK)
			rc = nvrm_managed_chan_give(m, g, c, 0);
	}
	/* the destroy of a channel returns nothing: a refusal is in errmsg */
	nvrm_managed_leave(m);
	return (rc);
}

/* Wait for the work of one GPU's registered channels to finish. */
int
nvrm_managed_drain_gpu(nvrm_managed *m, nvrm_managed_gpu *g)
{
	nvrm_managed_chan *c;
	int rc;

	if (!nvrm_owner_is_me(&m->owner))
		return (NVRM_OK);
	for (c = g->chans; c != NULL; c = c->next) {
		rc = drain_chan(m, c);
		if (rc != NVRM_OK)
			return (rc);
	}
	return (NVRM_OK);
}

int
nvrm_managed_drain(nvrm_managed *m)
{
	nvrm_managed_gpu *g;
	int rc = NVRM_OK;

	for (g = m->gpus; g != NULL && rc == NVRM_OK; g = g->next)
		rc = nvrm_managed_drain_gpu(m, g);
	return (rc);
}

/* A drain holds a channel for the length of one call of the session: the
 * call unmaps or unregisters after it, and a submit that came in between
 * would run on what is gone. */
void
nvrm_managed_resume(nvrm_managed *m)
{
	nvrm_managed_gpu *g;
	nvrm_managed_chan *c;

	for (g = m->gpus; g != NULL && m->nheld != 0; g = g->next)
		for (c = g->chans; c != NULL; c = c->next)
			if (c->held) {
				c->held = 0;
				m->nheld--;
				nvrm_chan_unhold(c->ch);
			}
}
