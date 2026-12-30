/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_internal.h - the backend provider table and the library's internals.
 */
#ifndef _NVRM_INTERNAL_H_
#define _NVRM_INTERNAL_H_

#include <sys/types.h>

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <time.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_event.h>
#include <nvrm/nvrm_monitor.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_chip.h"
#include "nvrm_platform.h"
#include "nvrm_methods.h"

#include "nvrm_fake.h"

#include "nvrm_backend.h"
#include "nvrm_mem_ops.h"
#include "nvrm_chan_ops.h"
#include "nvrm_va_limit.h"
#include "nvrm_client.h"
#include "nvrm_support.h"

/* nvrm_mem_client.c: the child of a fork makes the locks of the live clients
 * new (nvrm_owner.c calls it from its atfork handler). */
void	nvrm_clients_fork_prepare(void);
void	nvrm_clients_fork_parent(void);
void	nvrm_clients_fork_child(void);

/* nvrm_mem_va.c: a reservation that ends below `limit` (0: anywhere). */
int	nvrm_va_reserve_below(nvrm_client *cl, const nvrm_va_params *p,
	    uint64_t limit, uint64_t *va);

#endif /* _NVRM_INTERNAL_H_ */
