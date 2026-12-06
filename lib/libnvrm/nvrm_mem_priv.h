/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_priv.h - what the files of the memory core share (nvrm_mem*.c).
 */
#ifndef NVRM_MEM_PRIV_H
#define NVRM_MEM_PRIV_H

#include <pthread.h>

#include "nvrm_internal.h"

#define MIN_PAGE	4096ULL
/* The big page of video memory. */
#define BIG_PAGE	65536ULL

/*
 * The client's message is written and cleared under the client's error lock
 * (nvrm_client_fail() and nvrm_client_clear_err(), in nvrm_internal.h), so
 * that two threads of one client cannot write the buffer at the same time.
 * The lock is recursive, because the channel calls hold it across the memory
 * calls they make.  It is the client's only lock: a memory call holds it for
 * the whole call, and a channel call takes it after the channel's own lock,
 * so nothing waits for the client lock while it holds another client lock.
 */
static inline void
lock_err(nvrm_client *cl)
{
	(void)pthread_mutex_lock(&cl->errlock);
}

static inline void
unlock_err(nvrm_client *cl)
{
	(void)pthread_mutex_unlock(&cl->errlock);
}

/* The client's lock.  Every call of nvrm_mem(3) takes it: the calls that
 * make or drop an RM object must not run at the same time on one client, and
 * the caller may be several threads.  It is the same lock that guards the
 * client's message (see the note above lock_err()), so there is one lock and
 * no order to get wrong. */
static inline void
lock_client(nvrm_client *cl)
{
	(void)pthread_mutex_lock(&cl->errlock);
}

static inline void
unlock_client(nvrm_client *cl)
{
	(void)pthread_mutex_unlock(&cl->errlock);
}

/* A size member: 0 or the structure's size. */
static inline int
size_ok(uint32_t size, size_t want)
{
	return (size == 0 || size == want);
}

int	nvrm_mem_owner_check(nvrm_client *cl);
int	nvrm_mem_pool_take(nvrm_client *cl, int kind, int *fd);
int	nvrm_mem_map_desc_kind(int place);
void	nvrm_mem_count_failed(nvrm_client *cl, int rc);
int	nvrm_mem_adopt(nvrm_client *cl, int kind, nvrm_bmem *b,
	    const nvrm_bmem_info *bi, nvrm_mem **memp);
int	nvrm_mem_gmap_drop(nvrm_client *cl, nvrm_gmap **pp, int keep);
int	nvrm_mem_cmap_drop(nvrm_mem *m, nvrm_cmap **pp);

#endif
