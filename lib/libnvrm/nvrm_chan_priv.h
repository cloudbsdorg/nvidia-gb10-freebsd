/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan_priv.h - what the files of the channel core share
 * (nvrm_chan*.c). The core validates and orders submissions, owns the ring
 * and progress semaphore, and publishes each batch with a fixed barrier
 * sequence.
 */
#ifndef NVRM_CHAN_PRIV_H
#define NVRM_CHAN_PRIV_H

#include "nvrm_internal.h"

int	nvrm_chan_fail_locked(nvrm_client *cl, int rc, const char *fmt, ...);
int	nvrm_chan_size_ok(uint32_t size, size_t want);
int	nvrm_chan_owner_check(nvrm_client *cl);
int	nvrm_chan_owner_check_locked(nvrm_client *cl);
uint64_t	nvrm_chan_make_deadline(uint64_t timeout_ns);
int	nvrm_chan_deadline_reached(uint64_t deadline);
uint64_t	nvrm_chan_wait_timeout(uint64_t timeout_ns);
void	nvrm_chan_init_turn(nvrm_chan *ch);
void	nvrm_chan_queue_join(nvrm_chan *ch, nvrm_chan_waiter *w);
void	nvrm_chan_queue_leave(nvrm_chan *ch, nvrm_chan_waiter *w);
int	nvrm_chan_wait_turn(nvrm_chan *ch, uint64_t deadline);
void	nvrm_chan_sleep_for_progress(nvrm_chan *ch, uint64_t gen,
	    uint64_t deadline);
void	nvrm_chan_refresh_all(nvrm_chan *ch);
/* The channels of a client, held so that none is destroyed while the caller
 * looks at it, and no lock of the client is held meanwhile: the caller may
 * call the channel calls on each (a channel's lock comes before the client's
 * message lock, so a walk may not hold that one).  _pin_all returns them in
 * *vp (n of them; free with _unpin_all), or NVRM_E_NOMEM. */
int	nvrm_chan_pin_all(nvrm_client *cl, nvrm_chan ***vp, unsigned *np);
void	nvrm_chan_unpin_all(nvrm_chan **v, unsigned n);
/* The number of channels the calling thread holds. */
unsigned	nvrm_chan_pins_here(void);
int	nvrm_chan_is_dead(nvrm_chan *ch);
/* Refuse new submits and read the last point accepted (0 when the channel is
 * dead: nothing runs on it); each hold is given back with _unhold. */
int	nvrm_chan_hold(nvrm_chan *ch, uint64_t *point);
void	nvrm_chan_unhold(nvrm_chan *ch, unsigned holds);
int	nvrm_chan_lost(nvrm_chan *ch);
void	nvrm_chan_create_unwind(nvrm_chan *ch);
void	nvrm_chan_free(nvrm_chan *ch);

#endif
