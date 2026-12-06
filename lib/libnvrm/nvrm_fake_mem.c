/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem.c - the fake backend's software GPU memory model (libnvrm S2,
 * Track #2419).  No hardware, no driver: every memory test runs anywhere.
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
#include <sys/types.h>
#include <sys/capsicum.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"

#define FAKE_VRAM_MAX	(64ULL * 1024 * 1024)
#define FAKE_SYS_BYTES	(256ULL * 1024 * 1024)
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
	nvrm_va		*region[2];	/* [0] video, [1] system; offsets */
	fake_obj	*objs;
	unsigned	nclients;
} fake_dev;

typedef struct fake_res {
	struct fake_res	*next;
	uint64_t	va, bytes;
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
	fake_res	*res;
	fake_map	*maps;
	fake_obj	**exports;	/* references held for exports */
	unsigned	nexports;
	nvrm_bmem	*held;		/* objects whose free was refused */
	nvrm_bmem	*wrappers;	/* every wrapper the client still holds */
};

static fake_dev *devs;
static unsigned fail_nth[NVRM_FAKE_OP__COUNT];
/* The address the fake places the next VA reservation at (0: the address
 * the core picked).  The RM places the VA inside the VA space, so the
 * address the core picked is not the address the caller gets. */
static uint64_t va_place_at;
static uint64_t n_traps, n_checked;
static uint64_t next_serial = 1;	/* objects */
static uint64_t next_wrapper = 1;	/* nvrm_bmem wrappers */
static uint64_t host_page;	/* 0: sysconf(_SC_PAGESIZE) */
static unsigned live_objects, live_res, live_maps, live_clients;
static unsigned leaked_objects;

void
nvrm_fake_mem_fail(int op, unsigned nth)
{
	if (op > 0 && op < NVRM_FAKE_OP__COUNT)
		fail_nth[op] = nth;
}

void
nvrm_fake_mem_fail_clear(void)
{
	memset(fail_nth, 0, sizeof(fail_nth));
}

void
nvrm_fake_mem_host_page(uint64_t bytes)
{
	host_page = bytes;
}

/* The fake places the next VA reservation at this address (0: the address
 * the core picked). */
void
nvrm_fake_mem_va_place(uint64_t addr)
{
	va_place_at = addr;
}

/* 1 when this call of the operation is to fail. */
static int
injected(int op)
{
	if (fail_nth[op] == 0 || --fail_nth[op] != 0)
		return (0);
	return (1);
}

#define INJECT(op, err, errlen) do {					\
	if (injected(op)) {						\
		snprintf(err, errlen, "fake backend: operation %d failed "\
		    "(injected)", op);					\
		return (NVRM_E_RM);					\
	}								\
} while (0)

/* ---- devices ------------------------------------------------------------- */

/* The GPU's aperture, made on first use; *rc says why when NULL. */
static fake_dev *
dev_get(const nvrm_gpu *g, int *rc_out, char *err, size_t errlen)
{
	fake_dev *d;
	uint64_t vram;
	uint32_t id = nvrm_fake_gpu_id(g);
	int rc;

	for (d = devs; d != NULL; d = d->next)
		if (d->id == id) {
			d->nclients++;
			return (d);
		}
	*rc_out = NVRM_E_NOMEM;
	d = NVRM_CALLOC(1, sizeof(*d));
	if (d == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NULL);
	}
	vram = nvrm_fake_gpu_vram_kb(g) * 1024;
	d->vram_bytes = vram < FAKE_VRAM_MAX ? vram : FAKE_VRAM_MAX;
	d->fd = shm_open(SHM_ANON, O_RDWR, 0600);
	if (d->fd < 0) {
		snprintf(err, errlen, "fake backend: cannot make the "
		    "aperture: %s", strerror(errno));
		free(d);
		*rc_out = NVRM_E_IO;
		return (NULL);
	}
	rc = ftruncate(d->fd, d->vram_bytes + FAKE_SYS_BYTES);
	if (injected(NVRM_FAKE_OP_APERTURE_SIZE))
		rc = -1;
	if (rc != 0) {
		snprintf(err, errlen, "fake backend: cannot size the "
		    "aperture: %s", strerror(errno));
		close(d->fd);
		free(d);
		*rc_out = NVRM_E_IO;
		return (NULL);
	}
	d->id = id;
	d->region[1] = nvrm_va_new(d->vram_bytes,
	    d->vram_bytes + FAKE_SYS_BYTES);
	if (d->vram_bytes != 0)
		d->region[0] = nvrm_va_new(0, d->vram_bytes);
	if (d->region[1] == NULL || (d->vram_bytes != 0 &&
	    d->region[0] == NULL)) {
		snprintf(err, errlen, "out of memory");
		nvrm_va_destroy(d->region[0]);
		nvrm_va_destroy(d->region[1]);
		close(d->fd);
		free(d);
		return (NULL);
	}
	d->nclients = 1;
	d->next = devs;
	devs = d;
	return (d);
}

static void
dev_put(fake_dev *d)
{
	fake_dev **pp;
	fake_obj *o;

	if (--d->nclients != 0)
		return;
	for (pp = &devs; *pp != d; pp = &(*pp)->next)
		;
	*pp = d->next;
	/* A fork child frees its backend records but not the parent's objects.
	 * The in-process owner-hook test relies on the last client sweep. */
	while ((o = d->objs) != NULL) {
		d->objs = o->next;
		/* Counted clean only when every reference it still holds is a
		 * wrapper a child released; anything else is a leak. */
		live_objects--;
		leaked_objects += o->orphans < o->refs;
		free(o);
	}
	nvrm_va_destroy(d->region[0]);
	nvrm_va_destroy(d->region[1]);
	close(d->fd);
	free(d);
}

/* ---- objects ------------------------------------------------------------- */

static void
obj_unref(fake_obj *o)
{
	fake_dev *d = o->dev;
	fake_obj **pp;

	if (--o->refs != 0)
		return;
	nvrm_va_free(d->region[o->place == NVRM_PLACE_VIDMEM ? 0 : 1], o->off,
	    o->bytes);
	for (pp = &d->objs; *pp != o; pp = &(*pp)->next)
		;
	*pp = o->next;
	live_objects--;
	free(o);
}

static fake_obj *
obj_new(fake_dev *d, int place, uint64_t bytes, uint64_t align,
    uint64_t page_size)
{
	fake_obj *o;
	nvrm_va *region = d->region[place == NVRM_PLACE_VIDMEM ? 0 : 1];
	uint64_t off, host = host_page;

	if (region == NULL)
		return (NULL);
	if (host == 0)
		host = (uint64_t)sysconf(_SC_PAGESIZE);
	/* A CPU mapping is an mmap at the object's offset: host aligned. */
	if (align < host)
		align = host;
	o = NVRM_CALLOC(1, sizeof(*o));
	if (o == NULL)
		return (NULL);
	if (nvrm_va_alloc(region, bytes, align, 0, 0, &off) != NVRM_OK) {
		free(o);
		return (NULL);
	}
	o->dev = d;
	o->serial = next_serial++;
	o->off = off;
	o->bytes = bytes;
	o->page_size = page_size;
	o->place = place;
	o->refs = 1;
	o->next = d->objs;
	d->objs = o;
	live_objects++;
	return (o);
}

/* ---- client -------------------------------------------------------------- */

/*
 * Every wrapper the client made: the client close releases the objects
 * they hold, as the RM frees everything in a client.  A wrapper leaves the
 * list when it is freed; the one the core still holds (the memory of a
 * channel the device refused to stop) leaves it when the core forgets it.
 */
static void
wrapper_add(nvrm_bclient *c, nvrm_bmem *m)
{
	m->next = c->wrappers;
	c->wrappers = m;
}

static void
wrapper_del(nvrm_bclient *c, nvrm_bmem *m)
{
	nvrm_bmem **pp;

	for (pp = &c->wrappers; *pp != m; pp = &(*pp)->next)
		;
	*pp = m->next;
	m->next = NULL;
}

static int
fk_client_open(nvrm_backend *be, nvrm_gpu *g, const nvrm_open_cfg *cfg,
    nvrm_bclient **bcp, nvrm_vainfo *va, char *err, size_t errlen)
{
	nvrm_bclient *c;
	int rc;

	INJECT(NVRM_FAKE_OP_CLIENT_OPEN, err, errlen);
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	c->dev = dev_get(g, &rc, err, errlen);
	if (c->dev == NULL) {
		free(c);
		return (rc);
	}
	live_clients++;
	va->base = FAKE_VA_BASE;
	va->end = FAKE_VA_END;
	*bcp = c;
	return (NVRM_OK);
}

static void
fk_client_close(nvrm_bclient *c)
{
	nvrm_bmem *m;
	fake_map *g;
	fake_res *r;
	unsigned i;

	/* The objects the wrappers of this client hold die with the client:
	 * the RM frees everything in the client too.  The wrappers themselves
	 * are the core's: it forgets the one it still holds. */
	for (m = c->wrappers; m != NULL; m = m->next)
		if (m->o != NULL)
			obj_unref(m->o);
	/* What refused releases left behind goes with the client, as with the
	 * RM, where freeing the client frees everything in it. */
	while ((g = c->maps) != NULL) {
		c->maps = g->next;
		live_maps--;
		free(g);
	}
	while ((r = c->res) != NULL) {
		c->res = r->next;
		live_res--;
		free(r);
	}
	while ((m = c->held) != NULL) {
		c->held = m->held_next;
		free(m);
	}
	for (i = 0; i < c->nexports; i++)
		obj_unref(c->exports[i]);
	free(c->exports);
	live_clients--;
	dev_put(c->dev);
	free(c);
}

/* An export spare before its record is written: no mapping right.  Returns
 * 0, or nonzero on failure (the caller treats any nonzero as the limit
 * failing). */
static int
export_spare_limit(int fd)
{
	cap_rights_t rights;

	cap_rights_init(&rights, CAP_READ, CAP_PREAD, CAP_PWRITE, CAP_FSTAT);
	return (cap_rights_limit(fd, &rights));
}

static int
fk_desc_open(nvrm_bclient *c, int kind, int *fd, char *err, size_t errlen)
{
	int rc;

	INJECT(NVRM_FAKE_OP_DESC, err, errlen);
	/* A mapping descriptor is the software GPU's own node, whichever kind
	 * it is: the fake GPU has one node for both. */
	if (kind == NVRM_DESC_MAP || kind == NVRM_DESC_MAP_CTL)
		*fd = dup(c->dev->fd);
	else
		*fd = shm_open(SHM_ANON, O_RDWR, 0600);
	if (*fd < 0) {
		snprintf(err, errlen, "fake backend: cannot make a spare "
		    "descriptor: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	rc = kind == NVRM_DESC_EXPORT ? ftruncate(*fd, 64) : 0;
	if (injected(NVRM_FAKE_OP_DESC_SIZE))
		rc = -1;
	if (rc != 0) {
		snprintf(err, errlen, "fake backend: cannot size a spare "
		    "descriptor: %s", strerror(errno));
		close(*fd);
		return (NVRM_E_IO);
	}
	rc = kind == NVRM_DESC_EXPORT ? export_spare_limit(*fd) :
	    nvrm_cap_limit_desc(*fd, kind);
	if (injected(NVRM_FAKE_OP_LIMIT))
		rc = NVRM_E_CAPSICUM;
	if (rc != NVRM_OK) {
		snprintf(err, errlen, "fake backend: cannot limit a spare "
		    "descriptor");
		close(*fd);
		return (NVRM_E_CAPSICUM);
	}
	return (NVRM_OK);
}

/* ---- VA ------------------------------------------------------------------ */

/*
 * The VA reservation.  The fake GPU takes the address the core picked: it
 * has no RM to place it (the RM backend asks the RM, and the RM places the
 * VA inside the space, so the address the core picked is not the address the
 * caller gets).
 */
static int
fk_va_reserve(nvrm_bclient *c, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	nvrm_bres *r;

	INJECT(NVRM_FAKE_OP_VA_RESERVE, err, errlen);
	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	r->r = NVRM_CALLOC(1, sizeof(*r->r));
	if (r->r == NULL) {
		free(r);
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	r->c = c;
	r->r->va = va_place_at != 0 ? va_place_at : req->va;
	r->r->bytes = req->bytes;
	r->r->sparse = req->sparse;
	r->r->next = c->res;
	c->res = r->r;
	live_res++;
	*rp = r;
	*vap = r->r->va;
	va_place_at = 0;
	return (NVRM_OK);
}

static int
fk_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	fake_res **pp;

	if (!owner) {
		free(r);
		return (NVRM_OK);
	}
	INJECT(NVRM_FAKE_OP_VA_RELEASE, err, errlen);
	for (pp = &r->c->res; *pp != r->r; pp = &(*pp)->next)
		;
	*pp = r->r->next;
	live_res--;
	free(r->r);
	free(r);
	return (NVRM_OK);
}

/* ---- memory -------------------------------------------------------------- */

static int
fk_mem_alloc(nvrm_bclient *c, const nvrm_balloc *a, nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	nvrm_bmem *m;
	fake_obj *o;
	uint64_t ps = a->page_size;	/* the core always names one */

	INJECT(NVRM_FAKE_OP_ALLOC, err, errlen);
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	o = obj_new(c->dev, a->place, a->bytes,
	    a->alignment > ps ? a->alignment : ps, ps);
	if (o == NULL) {
		snprintf(err, errlen, "fake backend: out of %s memory",
		    a->place == NVRM_PLACE_VIDMEM ? "video" : "system");
		free(m);
		return (NVRM_E_NOMEM);
	}
	m->c = c;
	m->o = o;
	m->serial = next_wrapper++;
	m->bytes = o->bytes;
	wrapper_add(c, m);
	out->bytes = o->bytes;
	out->page_size = ps;
	out->place = a->place;
	out->handle = o->serial;
	/* The page kind the object has: a request of DEFAULT is the pitch
	 * layout, which is what the fake lays the object out in. */
	out->pte_kind = a->pte_kind == NVRM_PTE_KIND_DEFAULT ?
	    NVRM_PTE_KIND_PITCH : a->pte_kind;
	out->compress = a->compress;
	*mp = m;
	return (NVRM_OK);
}

static int
fk_mem_register(nvrm_bclient *c, void *addr, uint64_t bytes, nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	nvrm_bmem *m;

	INJECT(NVRM_FAKE_OP_REGISTER, err, errlen);
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	m->c = c;
	m->user = addr;
	m->serial = next_wrapper++;
	m->bytes = bytes;
	wrapper_add(c, m);
	out->bytes = bytes;
	out->page_size = 4096;
	out->place = NVRM_PLACE_SYSMEM;
	out->handle = m->serial;
	/* Registered pages are the caller's own: they have no page kind
	 * and no compression policy of their own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	*mp = m;
	return (NVRM_OK);
}

/* Whether the GPU mapping g was made by the wrapper m.  Two wrappers can
 * share one object (an import in the same client) or one set of user pages
 * (registered twice), so the object and the pages cannot tell them apart. */
static int
same_wrapper(const fake_map *g, const nvrm_bmem *m)
{
	return (g->wrapper == m->serial);
}

static int
mapped_somewhere(const nvrm_bmem *m)
{
	const fake_map *g;

	for (g = m->c->maps; g != NULL; g = g->next)
		if (same_wrapper(g, m))
			return (1);
	return (0);
}

static int
fk_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	if (!owner) {
		wrapper_del(m->c, m);
		if (m->o != NULL)
			m->o->orphans++;
		free(m);
		return (NVRM_OK);
	}
	/* Still mapped (an unmap was refused): like the RM, the mapping keeps
	 * the memory alive, until the client closes. */
	if (mapped_somewhere(m)) {
		m->held_next = m->c->held;
		m->c->held = m;
		return (NVRM_OK);
	}
	if (injected(NVRM_FAKE_OP_FREE)) {
		m->held_next = m->c->held;
		m->c->held = m;
		snprintf(err, errlen, "fake backend: operation %d failed "
		    "(injected)", NVRM_FAKE_OP_FREE);
		return (NVRM_E_RM);
	}
	wrapper_del(m->c, m);
	if (m->o != NULL)
		obj_unref(m->o);
	free(m);
	return (NVRM_OK);
}

/*
 * The local half of a release: the backend record goes, the device state
 * stays (the device may still be using the memory).  The core calls this
 * after the backend client closed, when the object died with the client.
 */
static void
fk_mem_forget(nvrm_bmem *m)
{
	free(m);
}

/* The same for a VA reservation: its record goes, the reservation died
 * with the client. */
static void
fk_res_forget(nvrm_bres *r)
{
	free(r);
}

static int
fk_map_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t offset,
    uint64_t length, int read_only, char *err, size_t errlen)
{
	fake_map *g;

	INJECT(NVRM_FAKE_OP_MAP_GPU, err, errlen);
	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	g->va = va;
	g->length = length;
	g->offset = offset;
	g->wrapper = m->serial;
	g->o = m->o;
	g->user = m->user;
	g->read_only = read_only;
	g->next = r->c->maps;
	r->c->maps = g;
	live_maps++;
	return (NVRM_OK);
}

static int
fk_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	fake_map **pp, *g;

	(void)length;
	if (!owner)
		return (NVRM_OK);
	INJECT(NVRM_FAKE_OP_UNMAP_GPU, err, errlen);
	for (pp = &r->c->maps; !same_wrapper(*pp, m) || (*pp)->va != va;
	    pp = &(*pp)->next)
		;
	g = *pp;
	*pp = g->next;
	live_maps--;
	free(g);
	return (NVRM_OK);
}

static int
fk_map_cpu(nvrm_bmem *m, int fd, unsigned prot, uint64_t fixed, void **addr,
    uint64_t *cookie, char *err, size_t errlen)
{
	void *p;
	int pr = ((prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0);
	int flags = MAP_SHARED;

	INJECT(NVRM_FAKE_OP_MAP_CPU, err, errlen);
	/* MAP_EXCL with MAP_FIXED: the kernel refuses an occupied range
	 * instead of replacing what is there.  A fixed mapping must never
	 * replace another mapping, and the check and the map are one step. */
	if (fixed != 0)
		flags |= MAP_FIXED | MAP_EXCL;
	p = mmap(fixed != 0 ? (void *)(uintptr_t)fixed : NULL, m->o->bytes, pr,
	    flags, fd, (off_t)m->o->off);
	if (p == MAP_FAILED) {
		if (nvrm_mmap_range_taken(fixed, errno)) {
			/* The kernel refuses an occupied range (ENOMEM on
			 * FreeBSD, EEXIST elsewhere) under MAP_FIXED|MAP_EXCL:
			 * the range is taken, and the mapping that is there
			 * stays.  Any other refusal is not about the range. */
			snprintf(err, errlen, "fake backend: the range at "
			    "0x%jx is already mapped or the address space is "
			    "exhausted (errno %d)", (uintmax_t)fixed, errno);
			return (NVRM_E_BUSY);
		}
		snprintf(err, errlen, "fake backend: mmap failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	*addr = p;
	*cookie = m->serial;
	return (NVRM_OK);
}

static int
fk_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner, char *err,
    size_t errlen)
{
	(void)cookie;
	munmap(addr, m->o->bytes);
	if (!owner)
		return (NVRM_OK);
	INJECT(NVRM_FAKE_OP_UNMAP_CPU, err, errlen);
	return (NVRM_OK);
}

/* Replace the mapping with anonymous memory, in place: the range stays
 * mapped and reads as zeros.  The fake has no driver to tell, so the
 * replacement is the whole of it: the range holds anonymous memory when the
 * call succeeds, and still holds the mapping when it does not. */
static int
fk_overmap_cpu(nvrm_bmem *m, const nvrm_cmap_info *cm, void *addr,
    int *replaced, char *err, size_t errlen)
{
	void *p;

	(void)m;
	*replaced = 0;
	INJECT(NVRM_FAKE_OP_OVERMAP_CPU, err, errlen);
	p = mmap(addr, cm->length, PROT_READ | PROT_WRITE,
	    MAP_FIXED | MAP_ANON, -1, 0);
	if (p == MAP_FAILED) {
		snprintf(err, errlen, "fake backend: the anonymous mapping "
		    "failed: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	*replaced = 1;
	/* The driver refuses to forget the mapping: the range is replaced
	 * and the call fails. */
	INJECT(NVRM_FAKE_OP_OVERMAP_CPU_REFUSED, err, errlen);
	return (NVRM_OK);
}

/* ---- sharing ------------------------------------------------------------- */

typedef struct export_rec {
	uint64_t magic, dev, serial;
} export_rec;

static int
fk_export_fd(nvrm_bmem *m, int fd, char *err, size_t errlen)
{
	export_rec rec = { EXPORT_MAGIC, 0, 0 };
	cap_rights_t rights;
	nvrm_bclient *c = m->c;
	fake_obj **n;
	ssize_t wr;
	int r;

	INJECT(NVRM_FAKE_OP_EXPORT, err, errlen);
	rec.dev = m->o->dev->id;
	rec.serial = m->o->serial;
	wr = pwrite(fd, &rec, sizeof(rec), 0);
	if (injected(NVRM_FAKE_OP_WRITE))
		wr = -1;
	if (wr != (ssize_t)sizeof(rec)) {
		snprintf(err, errlen, "fake backend: cannot write the export "
		    "record: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	cap_rights_init(&rights, CAP_READ, CAP_PREAD, CAP_FSTAT);
	r = cap_rights_limit(fd, &rights);
	if (injected(NVRM_FAKE_OP_RIGHTS))
		r = -1;
	if (r != 0) {
		snprintf(err, errlen, "fake backend: cannot limit the export "
		    "descriptor");
		return (NVRM_E_CAPSICUM);
	}
	n = NVRM_CALLOC(c->nexports + 1, sizeof(*n));
	if (n == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	if (c->nexports > 0)
		memcpy(n, c->exports, c->nexports * sizeof(*n));
	free(c->exports);
	c->exports = n;
	c->exports[c->nexports++] = m->o;
	m->o->refs++;
	m->o->exported = 1;
	return (NVRM_OK);
}

static int
fk_import_fd(nvrm_bclient *c, int fd, nvrm_bmem **mp, nvrm_bmem_info *out,
    char *err, size_t errlen)
{
	export_rec rec;
	fake_obj *o;
	nvrm_bmem *m;

	INJECT(NVRM_FAKE_OP_IMPORT, err, errlen);
	if (pread(fd, &rec, sizeof(rec), 0) != (ssize_t)sizeof(rec) ||
	    rec.magic != EXPORT_MAGIC) {
		snprintf(err, errlen, "fake backend: not an export descriptor");
		return (NVRM_E_RM);
	}
	for (o = c->dev->objs; o != NULL && o->serial != rec.serial;
	    o = o->next)
		;
	if (rec.dev != c->dev->id || o == NULL || !o->exported) {
		snprintf(err, errlen, "fake backend: the exported object is "
		    "not on this GPU, is gone, or was never exported");
		return (NVRM_E_RM);
	}
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	o->refs++;
	m->c = c;
	m->o = o;
	m->serial = next_wrapper++;
	m->bytes = o->bytes;
	wrapper_add(c, m);
	out->bytes = o->bytes;
	out->page_size = o->page_size;
	out->place = o->place;
	out->handle = o->serial;
	/* An imported object was made elsewhere: this client made no
	 * request for it, so it reports no page kind and no compression
	 * policy of its own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	*mp = m;
	return (NVRM_OK);
}

/* ---- the host and the attribute check ------------------------------------ */

static int
fk_host_arm64(void)
{
	const char *h = getenv("NVRM_FAKE_HOST");

	if (h != NULL && strcmp(h, "arm64") == 0)
		return (1);
	if (h != NULL && strcmp(h, "amd64") == 0)
		return (0);
#ifdef __aarch64__
	return (1);
#else
	return (0);
#endif
}

static int
fk_cpu_access(int attr, const volatile void *p, unsigned w, int write)
{
	(void)write;
	n_checked++;
	if (attr != NVRM_ATTR_DEVICE)
		return (0);
	if (w == 0 || w > ACCESS_MAX_WIDTH || (w & (w - 1)) != 0 ||
	    ((uintptr_t)p & (w - 1)) != 0) {
		n_traps++;
		return (-1);
	}
	return (0);
}

const nvrm_mem_ops nvrm_fake_mem_ops = {
	.client_open = fk_client_open,
	.client_close = fk_client_close,
	.desc_open = fk_desc_open,
	.va_reserve = fk_va_reserve,
	.va_release = fk_va_release,
	.mem_alloc = fk_mem_alloc,
	.mem_register = fk_mem_register,
	.mem_free = fk_mem_free,
	.mem_forget = fk_mem_forget,
	.res_forget = fk_res_forget,
	.map_gpu = fk_map_gpu,
	.unmap_gpu = fk_unmap_gpu,
	.map_cpu = fk_map_cpu,
	.unmap_cpu = fk_unmap_cpu,
	.overmap_cpu = fk_overmap_cpu,
	.export_fd = fk_export_fd,
	.import_fd = fk_import_fd,
	.host_arm64 = fk_host_arm64,
	.cpu_access = fk_cpu_access,
};

/* ---- the software GPU ------------------------------------------------------ */

static const fake_res *
res_at(const nvrm_bclient *c, uint64_t va)
{
	const fake_res *r;

	for (r = c->res; r != NULL; r = r->next)
		if (va >= r->va && va - r->va < r->bytes)
			return (r);
	return (NULL);
}

static const fake_map *
map_at(const nvrm_bclient *c, uint64_t va)
{
	const fake_map *g;

	for (g = c->maps; g != NULL; g = g->next)
		if (va >= g->va && va - g->va < g->length)
			return (g);
	return (NULL);
}

/* The next address after va where something starts: a mapping of the
 * reservation, or its end. */
static uint64_t
next_boundary(const nvrm_bclient *c, const fake_res *r, uint64_t va)
{
	const fake_map *g;
	uint64_t b = r->va + r->bytes;

	for (g = c->maps; g != NULL; g = g->next)
		if (g->va > va && g->va < b)
			b = g->va;
	return (b);
}

static void
gpu_copy(const nvrm_bclient *c, const fake_map *g, uint64_t va, void *buf,
    size_t n, int write)
{
	uint64_t off = g->offset + (va - g->va);

	if (g->user != NULL) {
		if (write)
			memcpy((char *)g->user + off, buf, n);
		else
			memcpy(buf, (char *)g->user + off, n);
	} else if (write)
		(void)pwrite(c->dev->fd, buf, n, (off_t)(g->o->off + off));
	else
		(void)pread(c->dev->fd, buf, n, (off_t)(g->o->off + off));
}

int
nvrm_fake_gpu_access(nvrm_client *cl, uint64_t va, void *buf, size_t len,
    int write)
{
	const nvrm_bclient *c = cl->bc;
	const fake_res *r;
	const fake_map *g;
	char *p = buf;
	uint64_t n;

	while (len > 0) {
		r = res_at(c, va);
		if (r == NULL)
			return (NVRM_FAKE_FAULT_UNMAPPED);
		g = map_at(c, va);
		if (g == NULL) {
			if (!r->sparse)
				return (NVRM_FAKE_FAULT_UNMAPPED);
			n = next_boundary(c, r, va) - va;
			if (n > len)
				n = len;
			if (!write)
				memset(p, 0, n);	/* sparse: zeros */
		} else {
			if (write && g->read_only)
				return (NVRM_FAKE_FAULT_READONLY);
			n = g->length - (va - g->va);
			if (n > len)
				n = len;
			gpu_copy(c, g, va, p, n, write);
		}
		va += n;
		p += n;
		len -= n;
	}
	return (0);
}

/* ---- test controls --------------------------------------------------------- */

void
nvrm_fake_mem_stats_get(nvrm_fake_mem_stats *st)
{
	const fake_dev *d;

	memset(st, 0, sizeof(*st));
	st->clients = live_clients;
	st->objects = live_objects;
	st->reservations = live_res;
	st->gpu_maps = live_maps;
	st->traps = n_traps;
	st->checked = n_checked;
	for (d = devs; d != NULL; d = d->next) {
		if (d->region[0] != NULL) {
			st->vram_free += nvrm_va_free_bytes(d->region[0]);
			st->vram_extents += nvrm_va_extents(d->region[0]);
		}
		st->sys_free += nvrm_va_free_bytes(d->region[1]);
		st->sys_extents += nvrm_va_extents(d->region[1]);
	}
}

void
nvrm_fake_mem_test_stats_get(nvrm_fake_mem_test_stats *st)
{
	nvrm_fake_mem_stats_get(&st->base);
	st->leaked_objects = leaked_objects;
}

/* Hold a reference on the wrapper's object that nothing will release: the
 * leak the last-close sweep exists to find. */
void
nvrm_fake_mem_test_leak_ref(nvrm_bmem *m)
{
	m->o->refs++;
}
