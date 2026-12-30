/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem.h - a per-device pool of 64-bit semaphore slots, the CPU wait on
 * them and the CPU signal.
 *
 * The pool is one object of system memory: the GPU reads and writes the
 * slots through a mapping of that memory, and the CPU reads and writes them
 * through a mapping of the same memory.  The pool is never a mapping of the
 * device's own memory (a BAR): a CPU wait reads the value constantly, and a
 * device mapping is not a memory the CPU may read that way.
 *
 * A slot is one 64-bit value with timeline semantics: a waiter is released
 * when the value has reached the one it wants, under the same circular
 * compare the GPU acquire uses.
 *
 * Threads and fork: several threads of one client may make and destroy pools
 * (the client's lists are under the client's lock) and read, wait on and
 * signal a slot; handing slots out and giving them back is for one thread at
 * a time.  A slot that was given back is refused by every call, without being
 * read.  After fork() the child must not use a pool: it may only
 * close it, which drops the child's copy of the memory and the descriptor.
 * The client close destroys every pool that is still live, so a pool must
 * not be used after the client is closed.
 */
#ifndef _NVRM_NVRM_SEM_H_
#define _NVRM_NVRM_SEM_H_

#include <nvrm/nvrm.h>

__BEGIN_DECLS

typedef struct nvrm_sem_pool nvrm_sem_pool;
typedef struct nvrm_sem_slot nvrm_sem_slot;

/* A slot is one 64-bit value. */
#define NVRM_SEM_SLOT_BYTES	8
/* The bits of address the narrowest semaphore field of a device holds. */
#define NVRM_SEM_ADDRESS_BITS	40
#define NVRM_SEM_SLOTS_DEFAULT	256
#define NVRM_SEM_SLOTS_MAX	65536

typedef struct nvrm_sem_pool_params {
	uint32_t	size;		/* sizeof(nvrm_sem_pool_params); 0 means that */
	uint32_t	slots;		/* the number of slots; 0 means the default */
	uint32_t	flags;		/* none yet: must be 0 */
	uint32_t	reserved;	/* must be 0 */
} nvrm_sem_pool_params;

/*
 * The external semaphore descriptor.  A semaphore is shared by handing over
 * two things: the export descriptor of the pool's memory (an RM export
 * descriptor, not a byte range of a file) and the index of the slot inside
 * that memory.  This structure is the documented form of the second, and it
 * names the first: the descriptor travels beside it.
 *
 * The fields are fixed: a peer that reads a different magic or version
 * refuses the descriptor instead of guessing.
 */
#define NVRM_SEM_EXT_MAGIC	0x4e564d53454d3031ULL
#define NVRM_SEM_EXT_VERSION	1

typedef struct nvrm_sem_ext {
	uint64_t	magic;		/* NVRM_SEM_EXT_MAGIC */
	uint32_t	version;	/* NVRM_SEM_EXT_VERSION */
	uint32_t	slot;		/* the slot index in the exported pool */
	uint32_t	slot_bytes;	/* NVRM_SEM_SLOT_BYTES */
	uint32_t	reserved;	/* must be 0 */
	uint64_t	pool_bytes;	/* the size of the exported pool */
} nvrm_sem_ext;

/* One slot and the value a waiter wants from it. */
typedef struct nvrm_sem_wait_req {
	nvrm_sem_slot	*slot;
	uint64_t	value;
} nvrm_sem_wait_req;

int	nvrm_sem_pool_create(nvrm_client *cl,
		    const nvrm_sem_pool_params *p, nvrm_sem_pool **poolp);
void	nvrm_sem_pool_destroy(nvrm_sem_pool *pool);
int	nvrm_sem_pool_alloc(nvrm_sem_pool *pool, nvrm_sem_slot **slotp);
int	nvrm_sem_pool_free(nvrm_sem_pool *pool, nvrm_sem_slot *slot);
int	nvrm_sem_pool_slot_va(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
	    uint64_t *va);
int	nvrm_sem_pool_read(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
	    uint64_t *value);
int	nvrm_sem_wait(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
	    uint64_t value, uint64_t timeout_ns);
int	nvrm_sem_wait_any(nvrm_sem_pool *pool,
	    const nvrm_sem_wait_req *reqs, unsigned n, unsigned *which,
	    uint64_t timeout_ns);
int	nvrm_sem_signal(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
	    uint64_t value);
int	nvrm_sem_export(nvrm_sem_pool *pool, nvrm_sem_slot *slot, int *fd,
	    nvrm_sem_ext *ext);
int	nvrm_sem_import(nvrm_client *cl, int fd, const nvrm_sem_ext *ext,
	    nvrm_sem_pool **poolp, nvrm_sem_slot **slotp);

__END_DECLS

#endif /* _NVRM_NVRM_SEM_H_ */
