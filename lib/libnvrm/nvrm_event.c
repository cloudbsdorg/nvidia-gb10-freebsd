/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_event.c - the OS event of a client: the descriptor a waiter polls(2)
 * for a wake, and the trigger that raises one.
 *
 * The descriptor belongs to the backend (it is the device's own character
 * device); the core waits on it, drains it and asks the backend to raise the
 * wake.  The client's events are listed, so that closing the client closes
 * them: a descriptor that outlives its client would be a descriptor of a
 * device the client no longer holds.
 *
 * The wait is a kevent(2) on a kqueue of the event when the descriptor can
 * be registered there, and poll(2) when it cannot: the descriptor of a
 * driver that answers poll(2) only is refused by the kqueue, and a kqueue
 * that fails later is given up.  Either way the event says which one it
 * waits with, and why it gave the other up.
 */
#include <sys/types.h>
#include <sys/event.h>

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"

int (*nvrm_poll_hook)(struct pollfd *, nfds_t, int);
int (*nvrm_kqueue_hook)(void);
int (*nvrm_kevent_hook)(int, const struct kevent *, int, struct kevent *,
    int, const struct timespec *);

/* The events that are alive: a second close of an event is an error, not a
 * second free. */
static nvrm_live_set live_events = NVRM_LIVE_SET_INIT;

/*
 * The sets of live handles.  Time: O(n) in the live handles of the set.
 * Space: O(1).
 */
void
nvrm_live_add(nvrm_live_set *set, nvrm_live *obj)
{
	(void)pthread_mutex_lock(&set->lock);
	obj->next = set->head;
	set->head = obj;
	(void)pthread_mutex_unlock(&set->lock);
}

int
nvrm_live_has(nvrm_live_set *set, const void *obj)
{
	const nvrm_live *it;
	int found = 0;

	(void)pthread_mutex_lock(&set->lock);
	for (it = set->head; it != NULL; it = it->next) {
		if (it == obj) {
			found = 1;
			break;
		}
	}
	(void)pthread_mutex_unlock(&set->lock);
	return (found);
}

int
nvrm_live_del(nvrm_live_set *set, const void *obj)
{
	nvrm_live **pp;
	int found = 0;

	(void)pthread_mutex_lock(&set->lock);
	for (pp = &set->head; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == obj) {
			*pp = (*pp)->next;
			found = 1;
			break;
		}
	}
	(void)pthread_mutex_unlock(&set->lock);
	return (found);
}

/* The nanoseconds of a millisecond, for the timeout of a kevent(2) wait. */
#define EV_NS_PER_MS	((long)NVRM_NSEC_PER_MSEC)
#define EV_MS_PER_SEC	1000

struct nvrm_event {
	nvrm_live	live;		/* first: the set of live events */
	nvrm_client	*cl;
	nvrm_bevent	*b;
	int		fd;
	int		kq;		/* the kqueue, or -1: wait with poll(2) */
	char		note[NVRM_EVENT_NOTE_BYTES];	/* why not the kqueue */
	nvrm_event	*next;
};

_Static_assert(offsetof(nvrm_event, live) == 0,
    "the live link is the first member: the pointer of the event is the link");

static int
ev_kqueue(void)
{
	return (nvrm_kqueue_hook != NULL ? nvrm_kqueue_hook() : kqueue());
}

static int
ev_kevent(int kq, const struct kevent *chg, int nchg, struct kevent *out,
    int nout, const struct timespec *to)
{
	if (nvrm_kevent_hook != NULL)
		return (nvrm_kevent_hook(kq, chg, nchg, out, nout, to));
	return (kevent(kq, chg, nchg, out, nout, to));
}

/* Give the kqueue up: the event waits with poll(2) from now on, and the
 * note says why. */
static void
ev_demote(nvrm_event *ev, const char *what, int err)
{
	if (ev->kq >= 0) {
		(void)close(ev->kq);
		ev->kq = -1;
	}
	(void)snprintf(ev->note, sizeof(ev->note), "%s: %s", what,
	    strerror(err));
}

/* Register the descriptor with a kqueue of its own for reading.  A refusal
 * is not a failure of the event: it waits with poll(2) and keeps the
 * reason. */
static void
ev_register(nvrm_event *ev)
{
	struct kevent kev;

	ev->kq = ev_kqueue();
	if (ev->kq < 0) {
		ev_demote(ev, "kqueue() was refused", errno);
		return;
	}
	EV_SET(&kev, ev->fd, EVFILT_READ, EV_ADD, 0, 0, NULL);
	if (ev_kevent(ev->kq, &kev, 1, NULL, 0, NULL) < 0)
		ev_demote(ev, "the kevent registration was refused", errno);
}

int
nvrm_event_open(nvrm_client *cl, nvrm_event **evp)
{
	const nvrm_event_ops *ops;
	nvrm_event *ev;
	int rc;

	if (evp != NULL)
		*evp = NULL;
	if (!nvrm_client_is_live(cl))
		return (NVRM_E_INVAL);
	if (evp == NULL)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "an event needs "
		    "somewhere to be returned"));
	ops = cl->ops->event;
	if (ops == NULL)
		return (nvrm_client_fail(cl, NVRM_E_NOTSUP, "the backend has "
		    "no OS event: a CPU wait needs one"));
	ev = NVRM_CALLOC(1, sizeof(*ev));
	if (ev == NULL)
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	(void)pthread_mutex_lock(&cl->errlock);
	rc = ops->open(cl->bc, &ev->b, cl->errmsg, sizeof(cl->errmsg));
	(void)pthread_mutex_unlock(&cl->errlock);
	if (rc != NVRM_OK) {
		free(ev);
		return (rc);
	}
	ev->cl = cl;
	ev->fd = ops->fd(ev->b);
	ev->kq = -1;
	ev_register(ev);
	/* The client's list is the client's own: it is changed under the
	 * client's lock, like every other list of the client. */
	(void)pthread_mutex_lock(&cl->errlock);
	ev->next = cl->events;
	cl->events = ev;
	(void)pthread_mutex_unlock(&cl->errlock);
	nvrm_live_add(&live_events, &ev->live);
	*evp = ev;
	return (NVRM_OK);
}

int
nvrm_event_close(nvrm_event *ev)
{
	nvrm_client *cl;
	nvrm_event **pp;

	if (ev == NULL)
		return (NVRM_OK);
	/* An event that is not alive was closed already (or its client was
	 * closed): there is nothing to close, and nobody to tell. */
	if (!nvrm_live_del(&live_events, ev))
		return (NVRM_E_INVAL);
	cl = ev->cl;
	(void)pthread_mutex_lock(&cl->errlock);
	/* A live event is on its client's list: it joined the list before the
	 * set, and it leaves the set (above) before the list. */
	for (pp = &cl->events; *pp != ev; pp = &(*pp)->next)
		;
	*pp = ev->next;
	(void)pthread_mutex_unlock(&cl->errlock);
	if (ev->kq >= 0)
		(void)close(ev->kq);
	cl->ops->event->close(ev->b);
	free(ev);
	return (NVRM_OK);
}

/* Close every event of a client: the client is closing. */
void
nvrm_event_release(nvrm_client *cl)
{
	while (cl->events != NULL)
		(void)nvrm_event_close(cl->events);
}

/* An event that is not alive (closed, or its client closed) is refused by
 * every call that names it, and nothing of it is read: its memory is gone. */
static int
event_alive(const nvrm_event *ev)
{
	return (ev != NULL && nvrm_live_has(&live_events, ev));
}

int
nvrm_event_fd(const nvrm_event *ev)
{
	return (event_alive(ev) ? ev->fd : -1);
}

int
nvrm_event_wait_kind(const nvrm_event *ev)
{
	if (!event_alive(ev))
		return (NVRM_EVENT_WAIT_NONE);
	return (ev->kq >= 0 ? NVRM_EVENT_WAIT_KEVENT : NVRM_EVENT_WAIT_POLL);
}

const char *
nvrm_event_note(const nvrm_event *ev)
{
	return (event_alive(ev) ? ev->note : "");
}

/* Wait on the kqueue: 1 readable, 0 timed out, -1 failed. */
static int
wait_kevent(nvrm_event *ev, int timeout_ms)
{
	struct kevent out;
	struct timespec ts, *tp = NULL;
	int rc;

	if (timeout_ms >= 0) {
		ts.tv_sec = timeout_ms / EV_MS_PER_SEC;
		ts.tv_nsec = (timeout_ms % EV_MS_PER_SEC) * EV_NS_PER_MS;
		tp = &ts;
	}
	rc = ev_kevent(ev->kq, NULL, 0, &out, 1, tp);
	if (rc < 0)
		return (-1);
	if (rc == 0)
		return (0);
	if ((out.flags & EV_ERROR) != 0) {
		errno = (int)out.data;
		return (-1);
	}
	return (1);
}

/* Wait with poll(2): 1 readable, 0 timed out, -1 failed. */
static int
wait_poll(nvrm_event *ev, int timeout_ms)
{
	struct pollfd pfd;
	int rc;

	pfd.fd = ev->fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	if (nvrm_poll_hook != NULL)
		rc = nvrm_poll_hook(&pfd, 1, timeout_ms);
	else
		rc = poll(&pfd, 1, timeout_ms);
	/* A signal that interrupted the wait is reported to the caller: the
	 * caller owns its own deadline, and it must not be extended by a
	 * wait that was cut short. */
	if (rc < 0)
		return (-1);
	/* A descriptor that is not open any more is a failure, not a
	 * descriptor with nothing to say. */
	if ((pfd.revents & POLLNVAL) != 0) {
		errno = EBADF;
		return (-1);
	}
	return ((pfd.revents & (POLLIN | POLLHUP | POLLERR)) != 0 ? 1 : 0);
}

int
nvrm_event_poll(nvrm_event *ev, int timeout_ms)
{
	int rc;

	if (!event_alive(ev)) {
		errno = EINVAL;
		return (-1);
	}
	if (ev->kq >= 0) {
		rc = wait_kevent(ev, timeout_ms);
		if (rc >= 0 || errno == EINTR)
			return (rc);
		/* The kqueue is refused: the wait goes on with poll(2). */
		ev_demote(ev, "the kevent wait was refused", errno);
	}
	return (wait_poll(ev, timeout_ms));
}

int
nvrm_event_drain(nvrm_event *ev)
{
	if (!event_alive(ev)) {
		errno = EINVAL;
		return (-1);
	}
	return (ev->cl->ops->event->drain(ev->b));
}

int
nvrm_event_trigger(nvrm_event *ev)
{
	if (!event_alive(ev))
		return (NVRM_E_INVAL);
	return (ev->cl->ops->event->trigger(ev->b));
}
