/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_client.h - the VA allocator, the mappings, the memory object, the
 *   semaphore pool and the client record.  Included only through
 *   nvrm_internal.h.
 */
#ifndef _NVRM_CLIENT_H_
#define _NVRM_CLIENT_H_

/* The VA range allocator (nvrm_va.c). */
typedef struct nvrm_va nvrm_va;
nvrm_va	*nvrm_va_new(uint64_t base, uint64_t end);
void	nvrm_va_destroy(nvrm_va *va);
int	nvrm_va_alloc(nvrm_va *va, uint64_t size, uint64_t align,
	    int have_fixed, uint64_t fixed, uint64_t *out);
int	nvrm_va_free(nvrm_va *va, uint64_t addr, uint64_t size);
/* Mark a range a backend placed as used: the address it chose, not ours. */
int	nvrm_va_take(nvrm_va *va, uint64_t addr, uint64_t size);
uint64_t nvrm_va_free_bytes(const nvrm_va *va);
unsigned nvrm_va_extents(const nvrm_va *va);

/*
 * The low window.  The fields that take an address below 2^40 (the GP
 * entries of a pushbuffer, the host semaphores of the narrow host classes,
 * the report semaphore and the QMD of a launch) are narrower than the VA
 * space, and a general reservation that fills the range below 2^40 leaves no
 * place for them.  A client keeps a window just below 2^40 for those
 * reservations (the ones that ask for a limit), the general reservations never
 * go into it, and when it is full a reservation with a limit asks the backend
 * again.  Its size is what a client may hold at once, each part named:
 *   channels         NVRM_VA_WINDOW_CHANNELS channels at the default ring
 *   launch areas     NVRM_VA_WINDOW_COMPUTE_QUEUES queues, each at most
 *                    NVRM_VA_WINDOW_AREA_BYTES (checked in nvrm_compute.c)
 *   semaphore pools  NVRM_VA_WINDOW_SEM_POOLS pools of the most slots
 * rounded up to NVRM_VA_WINDOW_ALIGN.
 */
enum {
	NVRM_VA_WINDOW_CHANNELS = 64,
	NVRM_VA_WINDOW_COMPUTE_QUEUES = 16,
	NVRM_VA_WINDOW_SEM_POOLS = 4,
	NVRM_VA_WINDOW_AREA_BYTES = 64 * 1024,
	NVRM_VA_WINDOW_ALIGN = 2 * 1024 * 1024
};

/* The CPU memory attribute rule (nvrm_mem.c).  wc is the capability flag
 * os_device_wc_active as the device reports it; coherency is NVRM_COH_*. */
int	nvrm_cpu_attr_rule(int place, int coherency, const nvrm_platform *host,
	    const nvrm_u64 *wc);

typedef struct nvrm_reserve {
	struct nvrm_reserve *next;
	uint64_t	va, bytes;
	int		sparse;
	nvrm_bres	*b;
	unsigned	nmaps;
} nvrm_reserve;

typedef struct nvrm_gmap {
	struct nvrm_gmap *next;
	uint64_t	va, length;
	nvrm_reserve	*res;
	nvrm_mem	*mem;
} nvrm_gmap;

/* One CPU mapping of an object: the address, the descriptor that carries
 * it and the protection it was made with. */
/*
 * A set of the handles that are alive.  A handle is a pointer the caller
 * keeps: after the object is destroyed, or the client that holds it is
 * closed, a call that names it would read freed memory.  The calls that
 * must refuse such a handle keep their objects in a set and look the handle
 * up before they touch it.  The link is the first member of the object, so
 * the pointer of the object is the pointer of the link.  The lock is a
 * leaf: nothing is called while it is held, and a set is as safe in a fork
 * child as the lock is (a child only releases what it holds).
 */
typedef struct nvrm_live {
	struct nvrm_live	*next;
} nvrm_live;
typedef struct nvrm_live_set {
	pthread_mutex_t	lock;
	nvrm_live	*head;
} nvrm_live_set;
#define NVRM_LIVE_SET_INIT	{ PTHREAD_MUTEX_INITIALIZER, NULL }
void	nvrm_live_add(nvrm_live_set *set, nvrm_live *obj);
int	nvrm_live_has(nvrm_live_set *set, const void *obj);
/* Returns 1 when the object was in the set, 0 when it was not. */
int	nvrm_live_del(nvrm_live_set *set, const void *obj);

typedef struct nvrm_cmap {
	struct nvrm_cmap	*next;
	uint64_t	addr;		/* the address the mapping has */
	uint64_t	length;
	int		fd;		/* the descriptor carrying the mapping */
	unsigned	prot;
	uint64_t	cookie;		/* what the backend needs to unmap it */
} nvrm_cmap;

struct nvrm_mem {
	nvrm_client	*cl;
	struct nvrm_mem	*next;
	nvrm_bmem	*b;
	int		kind, place, cpu_attr;
	uint64_t	bytes, page_size;
	unsigned	ngmaps;
	/* The CPU mappings of the object: there may be more than one, and
	 * each has its own descriptor. */
	nvrm_cmap	*cmaps;
	unsigned	ncmaps;
	uint64_t	handle;		/* the driver's handle of the object */
	uint32_t	pte_kind;		/* enum nvrm_pte_kind the object got */
	uint32_t	compress;		/* enum nvrm_compress the object got */
};

typedef struct nvrm_pool {
	int		*fd;
	unsigned	n, cap;
} nvrm_pool;

struct nvrm_client {
	nvrm_live	live;		/* first: the set of live clients */
	const nvrm_backend_ops *ops;
	const nvrm_mem_ops *mops;
	nvrm_bclient	*bc;
	nvrm_va		*va;
	uint64_t	va_base, va_end;
	uint64_t	va_granule;	/* nvrm_vainfo.granule, never 0 */
	nvrm_va		*low;		/* the low window (NULL: none) */
	uint64_t	low_base, low_end;
	uint32_t	va_class[NVRM_VA_CLASSES];	/* host, compute, copy */
	/* what the local memory area is sized from (the device's own, 0 when it
	 * reports none): the TPCs and the SMs of a TPC */
	uint32_t	tpc_count, mp_per_tpc;
	nvrm_reserve	*reserves;
	nvrm_gmap	*gmaps;
	nvrm_mem	*mems;
	nvrm_chan	*channels;
	nvrm_chan	*held;		/* destroy refused: kept until close */
	nvrm_chan	*deferred;	/* release deferred: kept until the
					 * backend client is gone */
	nvrm_event	*events;	/* the OS events open on this client */
	nvrm_sem_pool	*pools;		/* the semaphore pools of this client */
	struct nvrm_managed *managed;	/* the managed session it is in */
	nvrm_u64	vram_size;	/* from the device, as enumerated */
	nvrm_u64	wc_cap;
	nvrm_list	page_sizes;
	nvrm_u64	max_page_size;
	/* The warps and the blocks a multiprocessor holds (0 when the device
	 * does not say): the compute QMD's occupancy is built with them. */
	uint32_t	max_warps_per_mp, max_blocks_per_mp;
	const nvrm_platform *host;
	int		allow_map;
	nvrm_owner	owner;
	nvrm_pool	pool[NVRM_DESC__COUNT];	/* indexed by NVRM_DESC_* */
	nvrm_client_stats st;
	/* The client's one lock.  Every call of nvrm_mem(3) holds it for the
	 * whole call, so several threads may use one client at the same
	 * time, and every clear and write of errmsg goes through it.  It is
	 * recursive: the channel calls hold it across the memory calls they
	 * make.  There is no second client lock under it: it is the only
	 * lock of the client.
	 * LOCK ORDER (one, for the whole library): a channel's lock, then
	 * this lock, never the other way.  Channel calls that fail take this
	 * lock (nvrm_client_fail()) while they hold the channel's lock;
	 * nvrm_chan_destroy() and nvrm_client_close() hold this lock and
	 * never take any channel's lock, so no thread waits for a channel
	 * under it.  A close while another thread is inside a call on the
	 * client's objects is not supported (the handles are gone). */
	pthread_mutex_t	errlock;
	/* The list `channels` is walked by every channel's refresh (under that
	 * channel's own lock, not the client's) while another thread creates or
	 * destroys one: readers hold this for reading, the changes hold it for
	 * writing, and a channel is unlinked before its backend record goes.
	 * Order: a channel's lock, then this; errlock before this; nothing is
	 * taken while it is held. */
	pthread_rwlock_t chanlist;
	char		errmsg[160];
};

/*
 * The client's message.  Every clear and every write of it goes through the
 * client's error lock, so that two threads of one client cannot write the
 * buffer at the same time.  The lock is recursive (the channel calls hold
 * it across the memory calls they make) and it is the client's only lock.
 */
static inline void
nvrm_client_clear_err(nvrm_client *cl)
{
	(void)pthread_mutex_lock(&cl->errlock);
	cl->errmsg[0] = '\0';
	(void)pthread_mutex_unlock(&cl->errlock);
}

static inline int
nvrm_client_fail(nvrm_client *cl, int rc, const char *fmt, ...)
{
	va_list ap;

	(void)pthread_mutex_lock(&cl->errlock);
	va_start(ap, fmt);
	(void)vsnprintf(cl->errmsg, sizeof(cl->errmsg), fmt, ap);
	va_end(ap);
	(void)pthread_mutex_unlock(&cl->errlock);
	return (rc);
}

/*
 * What a failed fixed mmap(MAP_FIXED | MAP_EXCL) means: whether the range the
 * caller named could not be had because something may be mapped there.  An
 * occupied range is refused with ENOMEM on FreeBSD (checked on the running
 * kernel) and with EEXIST by other systems that have MAP_EXCL.  ENOMEM is also
 * what an exhausted address space gives, and the kernel does not tell the
 * two apart for MAP_EXCL, so the caller reports NVRM_E_BUSY with a message
 * that names both causes and the errno; any other errno, and every failure of
 * a mapping that is not at a fixed address, is not about the range
 * (NVRM_E_IO).
 */
static inline int
nvrm_mmap_range_taken(uint64_t fixed, int e)
{
	return (fixed != 0 && (e == ENOMEM || e == EEXIST));
}

#endif /* _NVRM_CLIENT_H_ */
