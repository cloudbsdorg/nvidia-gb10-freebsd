/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_priv.h - what the files of the fake backend's memory model
 * share (nvrm_fake_mem*.c): the record types, the state, the shared helpers.
 *
 * The fake backend models GPU memory in software, so its memory tests
 * can run without GPU hardware or a driver.
 *
 *   - Per GPU one anonymous shared object is the whole "video memory plus
 *     system memory" aperture: the first part is video memory (sized from the
 *     profile, capped), the rest system memory.  An object is a region of it,
 *     so a CPU mapping (a real mmap of the aperture at the region's offset,
 *     through a descriptor limited to the mapping right) and the software GPU
 *     see the same bytes, as a coherent machine would.
 *   - The GPU's virtual address space is a table: reservations (sparse or
 *     not) and mappings of objects into them.  nvrm_fake_gpu_access() reads or
 *     writes through it as the GPU would: an unmapped address faults, except
 *     in a sparse reservation, where it reads zeros and drops writes.
 *   - The memory attribute rule is checked: a primitive access to memory whose
 *     attribute is Device must be aligned and 1, 2, 4 or 8 bytes wide, like
 *     the hardware (NVRM_FAKE_HOST=arm64 or amd64 sets the host the rule sees).
 *   - A sharing descriptor is a small anonymous object holding a record that
 *     names the memory object; an import finds the object by it, and only an
 *     object that was exported.  The export keeps its object alive until the
 *     exporting client closes (the fake does not see a descriptor being
 *     closed).  An export spare is limited when it is opened, to what the
 *     fake needs of it (read, pread, pwrite, fstat; never a mapping right),
 *     and narrowed to read, pread and fstat once the record is written.
 *     The RM backend's spare is read-only from the start: the kernel writes
 *     its record, where the fake must write its own.
 *   - A release can be made to fail (nvrm_fake_mem_fail): like the RM, the
 *     fake then keeps what it held until the client closes.
 *
 * Process-wide state: use one thread.  After fork() the child shares the
 * aperture and has its own copy of the tables.
 */
#ifndef NVRM_FAKE_MEM_PRIV_H
#define NVRM_FAKE_MEM_PRIV_H

#include <stdint.h>
#include <stdio.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"

/* The shared pool of a profile that names no size of its own. */
#define FAKE_SYS_BYTES	(256ULL * 1024 * 1024)
/*
 * The one lock of the fake memory lists (the reservations and the GPU maps of
 * a client, the objects of a device, the counters).  Order: nvrm_fake_chan_lock
 * (the engine's) is taken BEFORE this one, never after, and nothing is called
 * with it held that takes another lock: it is a leaf.  The engine thread
 * reads the lists (nvrm_fake_gpu_access) under it, and every change of a list
 * is made under it, so a program that maps, unmaps or allocates while a copy
 * runs is not a race.  The checks that take the channel lock
 * (nvrm_fake_chan_busy_release) run before the operation takes this one.
 */
void nvrm_fake_mem_lock(void);
void nvrm_fake_mem_unlock(void);

/* nvrm_fake_chan.c: noted (and refused with NVRM_FAKE_FAIL=freebusy) when a
 * live channel of the client still has an unfinished point. */
int nvrm_fake_chan_busy_release(nvrm_bclient *bc, const char *what, char *err,
    size_t errlen);
#define FAKE_HIGH_ALIGN	(2ULL * 1024 * 1024)
#define FAKE_VA_BASE	0x10000ULL
/* The fake address space is 49 bits. */
#define FAKE_VA_BITS	49
#define FAKE_VA_END	(1ULL << FAKE_VA_BITS)
/* The widest access (bytes) the CPU makes to device memory. */
#define ACCESS_MAX_WIDTH ((unsigned)sizeof(uint64_t))
#define EXPORT_MAGIC	0x6e76726d65787030ULL

typedef struct fake_obj {
	struct fake_obj	*next;
	struct fake_dev	*dev;
	uint64_t	serial, off, bytes, page_size;
	int		place;
	int		exported;
	unsigned	orphans;	/* wrappers a fork child released (their
					 * references stay until the sweep) */
	unsigned	refs;
} fake_obj;

typedef struct fake_dev {
	struct fake_dev	*next;
	uint32_t	id;
	int		fd;
	uint64_t	vram_bytes;
	uint64_t	system_bytes;
	uint64_t	va_end;		/* the end of the GPU address space */
	uint64_t	va_granule;	/* the alignment of a fixed reservation (the profile's) */
	uint64_t	va_big;		/* the size unit of a fixed reservation (the profile's) */
	nvrm_va		*region[2];	/* [0] video, [1] system; offsets */
	fake_obj	*objs;
	unsigned	nclients;
} fake_dev;

typedef struct fake_res {
	struct fake_res	*next;
	uint64_t	va, bytes;
	uint64_t	span;	/* what it takes of the space: bytes raised to the granule when fixed */
	int		sparse;
} fake_res;

struct nvrm_bmem {
	nvrm_bclient	*c;
	fake_obj	*o;		/* NULL for registered user pages */
	void		*user;
	uint64_t	bytes;
	uint64_t	serial;		/* this wrapper, never reused */
	struct nvrm_bmem *held_next;	/* next in nvrm_bclient.held, while on it */
	struct nvrm_bmem *next;		/* next in nvrm_bclient.wrappers */
};

typedef struct fake_map {
	struct fake_map	*next;
	uint64_t	va, length, offset;
	uint64_t	wrapper;	/* serial of the nvrm_bmem that made it */
	fake_obj	*o;		/* what the software GPU reads: copied,
					 * as the wrapper may be gone */
	void		*user;
	int		read_only;
} fake_map;

struct nvrm_bres {
	fake_res	*r;		/* the parent's list outlives a child record */
	nvrm_bclient	*c;
};

struct nvrm_bclient {
	fake_dev	*dev;
	uint64_t	high_limited;	/* the same for a reservation with a limit */
	uint64_t	high_next;	/* NVRM_FAKE_VA_PLACEMENT=high: the next address down */
	fake_res	*res;
	fake_map	*maps;
	fake_obj	**exports;	/* references held for exports */
	unsigned	nexports;
	nvrm_bmem	*held;		/* objects whose free was refused */
	nvrm_bmem	*wrappers;	/* every wrapper the client still holds */
};

#define INJECT(op, err, errlen) do {					\
	if (nvrm_fake_mem_injected(op)) {				\
		snprintf(err, errlen, "fake backend: operation %d failed " \
		    "(injected)", op);					\
		return (NVRM_E_RM);					\
	}								\
} while (0)

/* The model's process-wide state (see above: use one thread). */
struct fake_mem_state {
	fake_dev	*devs;
	unsigned	fail_nth[NVRM_FAKE_OP__COUNT];
	/* The address the fake places the next VA reservation at (0: the
	 * address the core picked).  The RM places the VA inside the VA space,
	 * so the address the core picked is not the address the caller gets. */
	uint64_t	va_place_at;
	int		va_place_fixed;	/* a fixed request is placed there too */
	uint64_t	n_traps, n_checked;
	uint64_t	next_serial;	/* objects */
	uint64_t	next_wrapper;	/* nvrm_bmem wrappers */
	uint64_t	host_page;	/* 0: sysconf(_SC_PAGESIZE) */
	unsigned	live_objects, live_res, live_maps, live_clients;
	unsigned	leaked_objects;
};
extern struct fake_mem_state nvrm_fake_mem_st;

int	nvrm_fake_mem_injected(int op);
fake_dev *	nvrm_fake_mem_dev_get(const nvrm_gpu *g, int *rc_out,
	    char *err, size_t errlen);
void	nvrm_fake_mem_dev_put(fake_dev *d);
void	nvrm_fake_mem_obj_unref(fake_obj *o);
void	nvrm_fake_mem_wrapper_add(nvrm_bclient *c, nvrm_bmem *m);

/* The operations of the table (nvrm_fake_mem_attr.c), by the types of its
 * members. */
NVRM_MEM_OPS_DECLARE(nvrm_fake);
NVRM_MEM_OP_DECLARE(nvrm_fake, cpu_access);

#endif
