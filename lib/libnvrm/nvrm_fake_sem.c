/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_sem.c - the fake backend's OS event: one pipe per event, and
 * the raise the fake GPFIFO engine makes when the GPU releases a semaphore.
 *
 * The pipe stands in for the character device the driver answers poll(2) on:
 * the waiter polls the read end, the raise writes one byte to the write end,
 * and the drain consumes what arrived.  One pipe per event, so a wake is
 * never taken by another waiter.
 */
#include <sys/types.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_priv.h"
#include "nvrm_internal.h"

struct nvrm_bevent {
	struct nvrm_bevent	*next;
	nvrm_bclient		*bc;	/* the client that owns the event */
	int			fd;	/* the read end: the caller polls it */
	int			wfd;	/* the write end: the raise writes here */
};

static pthread_mutex_t event_lock = PTHREAD_MUTEX_INITIALIZER;
static nvrm_bevent *events;
static int event_fail;

/* Test seam: called after a drain, with the client the event belongs to.  A
 * test uses it to make a value appear while the waiter is between its two
 * reads, which is the window a lost wakeup would hide in. */
void (*nvrm_fake_event_drain_hook)(nvrm_bclient *bc);

/* The modes of the test seam nvrm_fake_event_fail(). */
#define FAIL_OPEN	0x1
#define FAIL_TRIGGER	0x2
#define FAIL_DRAIN	0x4

void
nvrm_fake_event_fail(int mode)
{
	__atomic_store_n(&event_fail, mode, __ATOMIC_RELEASE);
}

/* One byte wakes every waiter of the pipe.  The pipe holds one byte per
 * wake and the waiter drains it, so it cannot fill up. */
static int
event_write(nvrm_bevent *b)
{
	unsigned char byte = 1;

	if ((__atomic_load_n(&event_fail, __ATOMIC_ACQUIRE) & FAIL_TRIGGER) != 0)
		return (-1);
	(void)write(b->wfd, &byte, 1);
	return (0);
}

static int
fake_event_open(nvrm_bclient *bc, nvrm_bevent **bev, char *err, size_t errlen)
{
	nvrm_bevent *b;
	int pfd[2];

	*bev = NULL;
	if ((__atomic_load_n(&event_fail, __ATOMIC_ACQUIRE) & FAIL_OPEN) != 0) {
		snprintf(err, errlen, "fake backend: the event open failed "
		    "(injected)");
		return (NVRM_E_OPEN);
	}
	if (pipe2(pfd, O_CLOEXEC | O_NONBLOCK) != 0) {
		snprintf(err, errlen, "fake backend: pipe2 failed: %s",
		    strerror(errno));
		return (NVRM_E_OPEN);
	}
	b = NVRM_CALLOC(1, sizeof(*b));
	if (b == NULL) {
		close(pfd[0]);
		close(pfd[1]);
		snprintf(err, errlen, "fake backend: out of memory");
		return (NVRM_E_NOMEM);
	}
	b->bc = bc;
	b->fd = pfd[0];
	b->wfd = pfd[1];
	(void)pthread_mutex_lock(&event_lock);
	b->next = events;
	events = b;
	(void)pthread_mutex_unlock(&event_lock);
	*bev = b;
	return (NVRM_OK);
}

static void
fake_event_close(nvrm_bevent *b)
{
	nvrm_bevent **pp;

	(void)pthread_mutex_lock(&event_lock);
	for (pp = &events; *pp != b; pp = &(*pp)->next)
		;
	*pp = b->next;
	(void)pthread_mutex_unlock(&event_lock);
	close(b->fd);
	close(b->wfd);
	free(b);
}

static int
fake_event_fd(nvrm_bevent *b)
{
	return (b->fd);
}

static int
fake_event_drain(nvrm_bevent *b)
{
	unsigned char buf[64];
	int total = 0;

	if ((__atomic_load_n(&event_fail, __ATOMIC_ACQUIRE) & FAIL_DRAIN) != 0)
		return (-1);
	for (;;) {
		ssize_t n = read(b->fd, buf, sizeof(buf));

		if (n > 0) {
			total += (int)n;
			continue;
		}
		if (errno == EAGAIN)
			break;
		return (-1);
	}
	if (nvrm_fake_event_drain_hook != NULL)
		nvrm_fake_event_drain_hook(b->bc);
	return (total);
}

static int
fake_event_trigger(nvrm_bevent *b)
{
	if (event_write(b) != 0)
		return (NVRM_E_IO);
	return (NVRM_OK);
}

/* The raise the fake GPFIFO engine makes when the GPU releases a
 * semaphore: every event of that client wakes. */
void
nvrm_fake_event_raise(nvrm_bclient *bc)
{
	nvrm_bevent *b;

	/* NVRM_FAKE_FAIL=noevent: a card whose completion event never arrives.
	 * The work is done and the semaphore is written; nothing wakes, so every
	 * wait ends by its slice (the polling of the library). */
	if (nvrm_fake_fail("noevent"))
		return;

	(void)pthread_mutex_lock(&event_lock);
	for (b = events; b != NULL; b = b->next) {
		if (b->bc != bc)
			continue;
		(void)event_write(b);
	}
	(void)pthread_mutex_unlock(&event_lock);
}

nvrm_event_ops nvrm_fake_event_ops = {
	.open = fake_event_open,
	.close = fake_event_close,
	.fd = fake_event_fd,
	.drain = fake_event_drain,
	.trigger = fake_event_trigger,
};
