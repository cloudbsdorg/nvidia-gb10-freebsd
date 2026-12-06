/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem_priv.h - what the files of the semaphore pool share
 * (nvrm_sem*.c).
 */
#ifndef NVRM_SEM_PRIV_H
#define NVRM_SEM_PRIV_H

#include "nvrm_internal.h"

#include <sys/types.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The granularity of a reservation: the pool is reserved and mapped in
 * whole pages, and the slots that are left over are not used. */
#define NVRM_SEM_PAGE	4096ULL

struct nvrm_sem_pool {
	nvrm_live	live;		/* first: the set of live pools */
	nvrm_client	*cl;
	nvrm_mem	*mem;
	nvrm_event	*event;		/* NULL when the backend has none */
	uint64_t	va;		/* the GPU address of the pool */
	void		*cpu;		/* the CPU mapping */
	uint64_t	bytes;
	unsigned	nslots;
	nvrm_sem_slot	*tab;		/* the slots of the pool, by index */
	int		imported;	/* the memory came from a peer */
	struct nvrm_sem_pool *next;	/* the next pool of the client */
};

/*
 * A slot is a place in the table of its pool, never a separate allocation:
 * a slot that was given back is still memory of the pool, so a stale handle
 * is refused by comparing its address with the table, and nothing a stale
 * handle names is ever freed.  The handle is valid again when the same place
 * is handed out again.
 */
struct nvrm_sem_slot {
	unsigned	index;
	int		used;		/* handed out and not given back */
};

/* The pause of a spin loop. */
static inline void
sem_relax(void)
{
#if defined(__aarch64__)
	__asm__ __volatile__("yield" ::: "memory");
#elif defined(__amd64__)
	__asm__ __volatile__("pause" ::: "memory");
#else
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

extern nvrm_live_set nvrm_sem_live_pools;

nvrm_sem_slot *	nvrm_sem_nvrm_sem_table(unsigned slots);
void	nvrm_sem_pool_link(nvrm_sem_pool *pool);
void	nvrm_sem_pool_release_one(nvrm_sem_pool *pool);
int	nvrm_sem_slot_check(nvrm_sem_pool *pool, nvrm_sem_slot *slot);
uint64_t	nvrm_sem_slot_read(const nvrm_sem_pool *pool, unsigned index);
void	nvrm_sem_slot_write(nvrm_sem_pool *pool, unsigned index,
	    uint64_t value);

#endif
