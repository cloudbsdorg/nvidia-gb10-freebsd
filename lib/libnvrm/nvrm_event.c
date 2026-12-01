/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_event.c - the OS event of a client: the descriptor a waiter polls(2)
 * for a wake, and the trigger that raises one.
 *
 * The descriptor belongs to the backend (it is the device's own character
 * device); the core polls it, drains it and asks the backend to raise the
 * wake.  The client's events are listed, so that closing the client closes
 * them: a descriptor that outlives its client would be a descriptor of a
 * device the client no longer holds.
 */
#include <sys/types.h>

#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_internal.h"

int (*nvrm_poll_hook)(struct pollfd *, nfds_t, int);

struct nvrm_event {
	nvrm_client	*cl;
	nvrm_bevent	*b;
	int		fd;
	nvrm_event	*next;
};

/*
 * The client's one-line message about its most recent call.  Several
 * threads may call into one client, so the message is written under the
 * client's lock, like the channel calls do.  The v form takes an argument
 * list that has already been started.
 */
int
nvrm_client_failv(nvrm_client *cl, int rc, const char *fmt, va_list ap)
{
	(void)pthread_mutex_lock(&cl->errlock);
	(void)vsnprintf(cl->errmsg, sizeof(cl->errmsg), fmt, ap);
	(void)pthread_mutex_unlock(&cl->errlock);
	return (rc);
}

int
nvrm_client_fail(nvrm_client *cl, int rc, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = nvrm_client_failv(cl, rc, fmt, ap);
	va_end(ap);
	return (r);
}

int
nvrm_event_open(nvrm_client *cl, nvrm_event **evp)
{
	const nvrm_event_ops *ops = cl->ops->event;
	nvrm_event *ev;
	int rc;

	*evp = NULL;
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
	ev->next = cl->events;
	cl->events = ev;
	*evp = ev;
	return (NVRM_OK);
}

void
nvrm_event_close(nvrm_event *ev)
{
	nvrm_client *cl;
	nvrm_event **pp;

	if (ev == NULL)
		return;
	cl = ev->cl;
	(void)pthread_mutex_lock(&cl->errlock);
	for (pp = &cl->events; *pp != ev; pp = &(*pp)->next)
		;
	*pp = ev->next;
	(void)pthread_mutex_unlock(&cl->errlock);
	cl->ops->event->close(ev->b);
	free(ev);
}

/* Close every event of a client: the client is closing. */
void
nvrm_event_release(nvrm_client *cl)
{
	while (cl->events != NULL)
		nvrm_event_close(cl->events);
}

int
nvrm_event_fd(const nvrm_event *ev)
{
	return (ev->fd);
}

int
nvrm_event_poll(nvrm_event *ev, int timeout_ms)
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
nvrm_event_drain(nvrm_event *ev)
{
	return (ev->cl->ops->event->drain(ev->b));
}

int
nvrm_event_trigger(nvrm_event *ev)
{
	return (ev->cl->ops->event->trigger(ev->b));
}
