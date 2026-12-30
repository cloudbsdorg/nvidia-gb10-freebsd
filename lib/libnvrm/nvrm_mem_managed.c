/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed.c - the managed session: open and close, its references and
 *   its messages.  The GPUs registered in it are nvrm_mem_managed_gpu.c.  See
 *   nvrm_managed_priv.h for the order.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_managed_priv.h"
#include "nvrm_uvm_abi.h"

_Static_assert(NVRM_MANAGED_MSG <= NVRM_THREAD_MSG_BYTES, "session message fits");
static nvrm_live_set live_sessions = NVRM_LIVE_SET_INIT;
_Static_assert(offsetof(nvrm_managed, live) == 0,
    "the live link is the first member: the pointer of the session is the link");

/*
 * The hooks of a client and of a channel find their session through a pointer
 * the session cleared or kept while they were not looking, so they take a
 * reference first: a session that is closing is not handed out, and its
 * memory goes when the last reference does.  The lock is a leaf.
 */
static pthread_mutex_t refs_lock = PTHREAD_MUTEX_INITIALIZER;

int
nvrm_managed_acquire(nvrm_managed *m)
{
	int ok;

	(void)pthread_mutex_lock(&refs_lock);
	ok = nvrm_managed_is_live(m);
	if (ok)
		m->refs++;
	(void)pthread_mutex_unlock(&refs_lock);
	return (ok);
}

/* The session's memory, when nothing holds it and it is closed. */
static void
session_free(nvrm_managed *m)
{
	(void)pthread_mutex_destroy(&m->lock);
	free(m);
}

void
nvrm_managed_unref(nvrm_managed *m)
{
	int last;

	(void)pthread_mutex_lock(&refs_lock);
	m->refs--;
	last = m->refs == 0 && m->closed;
	(void)pthread_mutex_unlock(&refs_lock);
	if (last)
		session_free(m);
}

/* What every call on a handle without a session is told. */
static const char closed_msg[] = "the session was closed, or never opened";

int
nvrm_managed_is_live(const nvrm_managed *m)
{
	return (nvrm_live_has(&live_sessions, m));
}

int
nvrm_managed_fail(nvrm_managed *m, int rc, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	(void)vsnprintf(m->errmsg, sizeof(m->errmsg), fmt, ap);
	va_end(ap);
	return (rc);
}

int
nvrm_managed_step_fail(nvrm_managed *m, int rc, const char *what,
    const char *detail)
{
	return (nvrm_managed_fail(m, rc, "%s: %s", what, detail));
}

/* A message into a caller's buffer (none: no buffer). */
static void
put_msg(char *err, size_t errlen, const char *msg)
{
	if (err != NULL && errlen > 0)
		snprintf(err, errlen, "%s", msg);
}

void
nvrm_managed_copy_msg(const nvrm_managed *m, char *err, size_t errlen)
{
	put_msg(err, errlen, m->errmsg);
}

const char *
nvrm_managed_errmsg(nvrm_managed *m)
{
	if (!nvrm_managed_enter(m))
		return (closed_msg);
	const char *msg = nvrm_thread_buffer(m);

	(void)pthread_mutex_unlock(&m->lock);
	nvrm_managed_unref(m);
	return (msg);
}

/* Hold a reference from lookup through unlock, including on close. */
int
nvrm_managed_enter(nvrm_managed *m)
{
	if (!nvrm_managed_acquire(m))
		return (0);
	(void)pthread_mutex_lock(&m->lock);
	if (!m->closed)
		return (1);
	(void)pthread_mutex_unlock(&m->lock);
	nvrm_managed_unref(m);
	return (0);
}

void
nvrm_managed_leave(nvrm_managed *m)
{
	nvrm_managed_resume(m);
	memcpy(nvrm_thread_buffer(m), m->errmsg, sizeof(m->errmsg));
	(void)pthread_mutex_unlock(&m->lock);
	nvrm_managed_unref(m);
}

static uint64_t
init_flags(uint32_t flags)
{
	return (((flags & NVRM_MANAGED_DISABLE_HMM) ?
	    NVRM_UVM_INIT_DISABLE_HMM : 0) |
	    ((flags & NVRM_MANAGED_MULTI_PROCESS) ?
	    NVRM_UVM_INIT_MULTI_PROCESS : 0));
}

int
nvrm_managed_open(nvrm_client *cl, const nvrm_managed_params *p,
    nvrm_managed **mp, char *err, size_t errlen)
{
	char d[NVRM_MANAGED_MSG], cd[NVRM_MANAGED_MSG];
	nvrm_managed *m;
	int rc;

	if (mp == NULL)
		return (NVRM_E_INVAL);
	*mp = NULL;
	if (err == NULL || errlen == 0)
		return (NVRM_E_INVAL);
	err[0] = '\0';
	if (!nvrm_client_is_live(cl) || p == NULL) {
		snprintf(err, errlen, "a session needs a live client and its "
		    "parameters");
		return (NVRM_E_INVAL);
	}
	if (!nvrm_size_ok(p->size, sizeof(*p)) ||
	    (p->flags & ~NVRM_MANAGED_KNOWN_FLAGS) != 0) {
		snprintf(err, errlen, "nvrm_managed_params has the wrong size "
		    "or an unknown flag");
		return (NVRM_E_INVAL);
	}
	if (!nvrm_owner_is_me(&cl->owner)) {
		snprintf(err, errlen, "this process did not open the client");
		return (NVRM_E_DENIED);
	}
	if (cl->mops->uvm == NULL) {
		snprintf(err, errlen, "the backend has no UVM transport");
		return (NVRM_E_NOTSUP);
	}
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	m->ops = cl->mops->uvm;
	nvrm_owner_set(&m->owner);
	(void)pthread_mutex_init(&m->lock, NULL);
	d[0] = '\0';
	rc = m->ops->node_open(&m->b, d, sizeof(d));
	if (rc != NVRM_OK) {
		snprintf(err, errlen, "open the UVM device: %s", d);
		goto fail;
	}
	rc = m->ops->initialize(m->b, init_flags(p->flags), d, sizeof(d));
	if (rc != NVRM_OK) {
		snprintf(err, errlen, "UVM_INITIALIZE: %s", d);
		goto closed;
	}
	rc = m->ops->mm_bind(m->b, d, sizeof(d));
	if (rc != NVRM_OK) {
		snprintf(err, errlen, "UVM_MM_INITIALIZE: %s", d);
		goto closed;
	}
	nvrm_live_add(&live_sessions, &m->live);
	memcpy(nvrm_thread_buffer(m), m->errmsg, sizeof(m->errmsg));
	*mp = m;
	return (NVRM_OK);
closed:
	/* the refusal that is told is the step's, not the close's: the close
	 * writes into a buffer of its own */
	(void)m->ops->node_close(m->b, 1, cd, sizeof(cd));
fail:
	(void)pthread_mutex_destroy(&m->lock);
	free(m);
	return (rc);
}

/* Close the two descriptors; both are closed whatever the first says.  The
 * first refusal is the answer. */
static int
close_descriptors(nvrm_managed *m, int mine)
{
	char d[NVRM_MANAGED_MSG];
	int rc, first = NVRM_OK;

	d[0] = '\0';
	rc = m->ops->mm_unbind(m->b, mine, d, sizeof(d));
	if (rc != NVRM_OK)
		(void)nvrm_managed_step_fail(m, rc,
		    "close the UVM memory-map descriptor", d);
	nvrm_managed_keep_first(m, &first, rc);
	d[0] = '\0';
	rc = m->ops->node_close(m->b, mine, d, sizeof(d));
	if (rc != NVRM_OK)
		(void)nvrm_managed_step_fail(m, rc,
		    "close the UVM descriptor", d);
	nvrm_managed_keep_first(m, &first, rc);
	return (first);
}

int
nvrm_managed_close(nvrm_managed *m, char *err, size_t errlen)
{
	int rc, first;
	int mine;

	put_msg(err, errlen, "");
	if (m == NULL)
		return (NVRM_OK);
	if (!nvrm_managed_enter(m)) {
		put_msg(err, errlen, closed_msg);
		return (NVRM_E_INVAL);
	}
	m->errmsg[0] = '\0';
	mine = nvrm_owner_is_me(&m->owner);
	m->first = NVRM_OK;
	rc = nvrm_managed_drain(m);
	if (rc != NVRM_OK) {
		nvrm_managed_copy_msg(m, err, errlen);
		nvrm_managed_leave(m);
		return (rc);
	}
	/* Unmap, unregister in the reverse order, close the descriptors. */
	first = nvrm_managed_ranges_release(m);
	while (m->gpus != NULL) {
		rc = nvrm_managed_gpu_remove_locked(m, m->gpus, 1);
		nvrm_managed_keep_first(m, &first, rc);
	}
	rc = close_descriptors(m, mine);
	nvrm_managed_keep_first(m, &first, rc);
	/* the session goes: the first refusal is told here, not later */
	if (m->first != NVRM_OK)
		memcpy(m->errmsg, m->first_msg, sizeof(m->errmsg));
	nvrm_managed_copy_msg(m, err, errlen);
	/* closed: no hook is handed the session from now on, and the memory
	 * goes now, or with the last hook that holds it */
	(void)pthread_mutex_lock(&refs_lock);
	(void)nvrm_live_del(&live_sessions, m);
	m->closed = 1;
	(void)pthread_mutex_unlock(&refs_lock);
	nvrm_managed_leave(m);
	return (first);
}
