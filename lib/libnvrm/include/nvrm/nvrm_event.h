/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_event.h - the OS event descriptor of a client: a descriptor a caller
 * polls(2) for a wake, and the trigger that raises one.
 *
 * The descriptor is the device's own: the character device the driver
 * answers poll(2) on.  A waiter blocks in poll(2) on it and is woken when
 * the device raises its notification; the trigger raises that notification
 * from the CPU.
 *
 * A descriptor belongs to the thread that opened it: it is opened, used and
 * closed by one thread, and a wake is never taken by another waiter, because
 * draining the descriptor is that thread's own act.
 */
#ifndef _NVRM_NVRM_EVENT_H_
#define _NVRM_NVRM_EVENT_H_

#include <nvrm/nvrm.h>

__BEGIN_DECLS

typedef struct nvrm_event nvrm_event;

/*
 * Open the event descriptor of a client.  On failure *evp is NULL.
 */
int	nvrm_event_open(nvrm_client *cl, nvrm_event **evp);

/*
 * Close a descriptor.  It accepts NULL.  A descriptor still open when the
 * client is closed is closed with it.
 */
void	nvrm_event_close(nvrm_event *ev);

/*
 * The descriptor to poll(2).  It is owned by the event: the caller must not
 * close it, and must not read from it (the event drains it).
 */
int	nvrm_event_fd(const nvrm_event *ev);

/*
 * Wait for the descriptor to become readable.  It returns 1 when it is
 * readable, 0 when the timeout passed and -1 on failure, with errno set.
 * A timeout of -1 waits without a limit and 0 does not wait at all.
 *
 * A signal that interrupted the wait is reported as a failure with errno
 * set to EINTR: the caller owns its own deadline, and it must not be
 * extended by a wait that was cut short.
 */
int	nvrm_event_poll(nvrm_event *ev, int timeout_ms);

/*
 * Consume what the descriptor has, so the next poll waits again.  It
 * returns the number of bytes consumed, or -1 on failure.
 */
int	nvrm_event_drain(nvrm_event *ev);

/*
 * Raise the wake: the notification the descriptor waits for.  It returns
 * NVRM_OK, or an error code when the backend cannot raise it.
 */
int	nvrm_event_trigger(nvrm_event *ev);

__END_DECLS

#endif /* _NVRM_NVRM_EVENT_H_ */
