/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem.h - libnvrm: GPU memory and virtual address space of a client: the
 *   types and the calls of nvrm_mem(3).
 */
#ifndef _NVRM_MEM_H_
#define _NVRM_MEM_H_

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_device.h>

/*
 * ---- Memory and virtual address space (nvrm_mem(3)) -----------------------
 *
 * nvrm_client_open() makes one RM client for one GPU: its own descriptors, its
 * own VA space (the library hands out the addresses; the RM maps at exactly
 * the ones asked for) and every memory object made through it.  The client is
 * independent of the nvrm_ctx it was opened from and may outlive it.  Closing
 * the client frees every object, mapping and reservation still in it.
 *
 * Capsicum: all descriptors are opened and limited here; after cap_enter() the
 * client keeps working.  CPU mapping needs NVRM_OPEN_ALLOW_MAP: without it
 * nvrm_mem_map_cpu() is refused with NVRM_E_DENIED, and no descriptor that
 * could be mapped exists.
 *
 * CPU access follows the memory attribute rule (nvrm(7), Memory attributes):
 * the attribute a mapping gets is nvrm_mem_info.cpu_attr.  Through NVRM_ATTR_DEVICE only
 * aligned accesses of 1, 2, 4 or 8 bytes are safe; use nvrm_mem_read() and
 * nvrm_mem_write(), which obey the rule, or follow it in your own code.
 *
 * The calls of one client take the client's own lock, so several threads may
 * use one client at the same time.
 * After fork() the RM client still belongs to the parent.  In the child, a
 * call that would create or act on RM objects is refused with NVRM_E_DENIED;
 * a release (unmap, free, VA release, close) succeeds and drops only the
 * child's records; the getters and nvrm_mem_read()/nvrm_mem_write() are not
 * checked, and CPU mappings the child inherited still reach the memory: a
 * caller that wants the child kept out unmaps them before fork(), or marks
 * them with minherit(2) INHERIT_NONE.
 *
 * Structures with a size member: set it to sizeof the structure, or to 0,
 * which means the same; any other value is refused with NVRM_E_INVAL.
 */
typedef struct nvrm_client nvrm_client;
typedef struct nvrm_mem nvrm_mem;

#define NVRM_OPEN_ALLOW_MAP	0x1	/* CPU mapping (and the descriptors it needs) */
#define NVRM_OPEN_KNOWN_FLAGS	NVRM_OPEN_ALLOW_MAP

typedef struct nvrm_open_opts {
	uint32_t	size;		/* sizeof(nvrm_open_opts); 0 means that */
	uint32_t	flags;		/* NVRM_OPEN_* */
	/* Spare descriptors opened at once, for use after cap_enter(): each CPU
	 * mapping or export consumes one for good (the count is a budget over
	 * the client's life in capability mode, not a pool that refills). */
	uint32_t	map_slots;	/* with ALLOW_MAP: mapping descriptors (0 means 16) */
	uint32_t	export_slots;	/* export descriptors (0 means 4) */
} nvrm_open_opts;

#define NVRM_MAP_SLOTS_DEFAULT		16
#define NVRM_EXPORT_SLOTS_DEFAULT	4
#define NVRM_SLOTS_MAX			1024

enum nvrm_mem_kind {
	NVRM_MEM_VRAM = 1,	/* the GPU's own memory (system memory where it has none) */
	NVRM_MEM_SYSMEM,	/* system memory the GPU can reach, CPU-coherent */
	NVRM_MEM_USER,		/* registered pages of the caller's address space */
	NVRM_MEM_IMPORTED	/* imported from a descriptor */
};

enum nvrm_place {
	NVRM_PLACE_VIDMEM = 1,
	NVRM_PLACE_SYSMEM
};

enum nvrm_cpu_attr {
	NVRM_ATTR_CACHED = 1,	/* write-back: any access */
	NVRM_ATTR_WC,		/* write-combining (arm64: Normal non-cacheable) */
	NVRM_ATTR_DEVICE	/* arm64 Device-nGnRE: aligned 1/2/4/8 byte accesses only */
};

#define NVRM_CPU_READ		0x1
#define NVRM_CPU_WRITE		0x2

typedef struct nvrm_vaspace_info {
	uint32_t	size;
	uint64_t	base;		/* lowest usable address */
	uint64_t	end;		/* one past the highest */
	uint64_t	free_bytes;	/* not reserved */
} nvrm_vaspace_info;

#define NVRM_VA_SPARSE		0x1	/* unmapped addresses read as zero, not fault */
#define NVRM_VA_KNOWN_FLAGS	NVRM_VA_SPARSE

typedef struct nvrm_va_params {
	uint32_t	size;		/* sizeof(nvrm_va_params); 0 means that */
	uint32_t	flags;		/* NVRM_VA_* */
	uint64_t	bytes;
	uint64_t	alignment;	/* a power of two (0 means 4 KiB); at least
					   the page size of what is mapped there */
	uint64_t	fixed;		/* 0 means the library picks; else the address */
	/* NVRM_2.5: appended, so every earlier member keeps its offset.  The
	 * reservation ends at or below this address (the address just past
	 * its last byte is at most limit): for a caller that puts the address
	 * into a field narrower than the VA space (nvrm_class_va_limit says
	 * how wide).  0 means anywhere.  Read only when size is
	 * sizeof(nvrm_va_params): a size of 0, or the size of the structure
	 * before NVRM_2.5 (NVRM_VA_PARAMS_SIZE_2_4), is the structure without
	 * it, so a caller built against NVRM_2.4 is served as it was.  A caller that
	 * sets limit must set size too: with a size of 0 the limit is ignored and no
	 * error is given. */
	uint64_t	limit;
} nvrm_va_params;
/* sizeof(nvrm_va_params) of NVRM_2.4: what its callers put in size. */
#define NVRM_VA_PARAMS_SIZE_2_4	offsetof(nvrm_va_params, limit)

/*
 * What an address may be used for, and how many bits of address the field of
 * the class that takes it holds (NVRM_2.5).  The classes are the host
 * (GPFIFO), compute and copy classes of the device (nvrm_device_info
 * cls_gpfifo, cls_compute, cls_copy).
 */
enum nvrm_va_use {
	NVRM_VA_USE_PUSHBUFFER = 1,	/* a pushbuffer named by a GP entry (host class) */
	NVRM_VA_USE_HOST_SEMAPHORE,	/* the address of a host semaphore (host class) */
	NVRM_VA_USE_REPORT_SEMAPHORE,	/* the report semaphore of a compute launch */
	NVRM_VA_USE_QMD,		/* the QMD of a launch, named in SEND_PCAS_A */
	NVRM_VA_USE_PROGRAM,		/* the program, the constant buffer and the
					 * local memory a QMD names */
	NVRM_VA_USE_COPY		/* a source or destination of the copy engine */
};

typedef struct nvrm_mem_params {
	/* sizeof(nvrm_mem_params), or offsetof(nvrm_mem_params, pte_kind) for a
	 * caller built against NVRM_2.0.  0 means the NVRM_2.0 structure (up to
	 * pte_kind), never the grown one: pte_kind and compress are read only
	 * when size says they are there. */
	uint32_t	size;
	uint32_t	kind;		/* NVRM_MEM_VRAM or NVRM_MEM_SYSMEM */
	uint32_t	flags;		/* none yet: must be 0 */
	uint32_t	reserved;	/* must be 0 */
	uint64_t	bytes;		/* rounded up to the page size */
	uint64_t	alignment;	/* a power of two (0 means the page size) */
	/* One of 4 KiB, 64 KiB, 2 MiB or 512 MiB that the GPU lists; or 0,
	 * for which the library picks 64 KiB when the object is video memory
	 * of at least 64 KiB and the GPU lists 64 KiB, and 4 KiB otherwise.
	 * nvrm_mem_info.page_size is the page size mappings are checked
	 * against: what the object got, or for an import the smallest page
	 * the RM's answer allows (nvrm_mem(3)). */
	uint64_t	page_size;
	/* The page kind of the object (the kind of the page table entries
	 * the GPU builds for it) and whether the object may be compressed.
	 * NVRM_2.1: appended, so an earlier member keeps its offset. */
	uint32_t	pte_kind;	/* enum nvrm_pte_kind */
	uint32_t	compress;	/* enum nvrm_compress */
} nvrm_mem_params;

/* The page kind (the PTE kind) of an allocation: how the GPU addresses the
 * pages of the object.  NVRM_PTE_KIND_DEFAULT lets the library pick, which
 * is the pitch layout every generation supports. */
enum nvrm_pte_kind {
	NVRM_PTE_KIND_DEFAULT = 0,
	NVRM_PTE_KIND_PITCH = 1,
	NVRM_PTE_KIND_BLOCK_LINEAR = 2,
	NVRM_PTE_KIND_SWIZZLED = 3
};
/* The highest page kind this version knows: a request above it is refused.
 * The value is an upper bound, not a bitmask: a caller tests a kind with
 * "kind <= NVRM_PTE_KIND_MAX_KNOWN", never with a mask. */
#define NVRM_PTE_KIND_MAX_KNOWN	NVRM_PTE_KIND_SWIZZLED

/* Whether an allocation may be compressed.  NVRM_COMPRESS_NONE asks for no
 * compression, NVRM_COMPRESS_REQUIRED asks for it, NVRM_COMPRESS_ANY lets
 * the driver decide. */
enum nvrm_compress {
	NVRM_COMPRESS_NONE = 0,
	NVRM_COMPRESS_REQUIRED = 1,
	NVRM_COMPRESS_ANY = 2
};
/* The highest compression policy this version knows: a request above it is
 * refused.  The value is an upper bound, not a bitmask. */
#define NVRM_COMPRESS_MAX_KNOWN	NVRM_COMPRESS_ANY

#define NVRM_MAP_READ_ONLY	0x1	/* the GPU may only read through this mapping */
#define NVRM_MAP_KNOWN_FLAGS	NVRM_MAP_READ_ONLY

typedef struct nvrm_gpu_map_params {
	uint32_t	size;		/* sizeof(nvrm_gpu_map_params); 0 means that */
	uint32_t	flags;		/* NVRM_MAP_* */
	uint64_t	va;		/* the address, inside a reservation */
	uint64_t	offset;		/* into the object; a multiple of its page size */
	uint64_t	length;		/* 0 means to the end of the object */
} nvrm_gpu_map_params;

typedef struct nvrm_mem_info {
	/* sizeof(nvrm_mem_info), or offsetof(nvrm_mem_info, handle) for a caller
	 * built against NVRM_2.0.  0 means the NVRM_2.0 structure: nothing is
	 * written past it.  Set sizeof for every member. */
	uint32_t	size;
	uint32_t	kind;		/* enum nvrm_mem_kind */
	uint32_t	place;		/* enum nvrm_place */
	uint32_t	cpu_attr;	/* enum nvrm_cpu_attr a CPU mapping gets */
	uint64_t	bytes;
	uint64_t	page_size;
	uint32_t	cpu_mapped;	/* 1 when the object has a CPU mapping */
	uint32_t	gpu_maps;
	/* NVRM_2.1: appended, so an earlier member keeps its offset. */
	uint64_t	handle;		/* the driver's handle of the object */
	uint32_t	cpu_mappings;	/* how many CPU mappings the object has */
	uint32_t	pte_kind;	/* enum nvrm_pte_kind: the page kind the
				 * object has.  A request of
				 * NVRM_PTE_KIND_DEFAULT is resolved to the
				 * pitch layout; NVRM_PTE_KIND_DEFAULT in a
				 * report means the object has no page kind
				 * of its own (registered user pages, an
				 * imported object). */
	/* enum nvrm_compress: the compression policy the object was made
	 * with.  The driver decides whether it is compressed; this is
	 * what was asked for. */
	uint32_t	compress_policy;
} nvrm_mem_info;

/* Where and how a CPU mapping is made.  NVRM_2.1. */
typedef struct nvrm_cpu_map_params {
	uint32_t	size;		/* sizeof(nvrm_cpu_map_params); 0 means that */
	uint32_t	prot;		/* NVRM_CPU_READ and/or NVRM_CPU_WRITE */
	/* The address the mapping must have, or 0 for one the library
	 * picks.  A fixed address must be a multiple of the host page
	 * size, and the range it covers must be free of other mappings. */
	uint64_t	fixed;
	/* Room for later options.  Must be zero: a nonzero value is
	 * refused with NVRM_E_INVAL, so a caller built for a later meaning
	 * of the members cannot silently get this version's behaviour. */
	uint32_t	reserved[4];
} nvrm_cpu_map_params;

/* What a client holds now and what it has done: leak checks read this.
 * size is 0 or sizeof(nvrm_client_stats) for the whole structure, or
 * offsetof(nvrm_client_stats, live_channels) for a caller built against
 * NVRM_1.1 (that much is filled).  The members past the size the call
 * returns are not written, so check size on return. */
typedef struct nvrm_client_stats {
	uint32_t	size;
	uint32_t	reserved;
	uint64_t	allocs, frees;		/* memory objects, ever */
	uint64_t	live_mem, live_bytes;
	uint64_t	live_reservations, live_gpu_maps, live_cpu_maps;
	uint64_t	spare_descriptors;	/* pre-opened and unused */
	/* Releases the RM refused (an unmap or a free): what they held stays
	 * with the RM client until it closes, and its VA is never handed out
	 * again. */
	uint64_t	failed_releases;
	uint64_t	live_channels, channels_created;
} nvrm_client_stats;

__BEGIN_DECLS
/* ---- Memory and virtual address space: nvrm_mem(3) ---- */
int		nvrm_client_open(const nvrm_device *dev,
		    const nvrm_open_opts *opts, nvrm_client **clp, char *err,
		    size_t errlen);
void		nvrm_client_close(nvrm_client *cl);
/* One line about the most recent call on the client: "" when it succeeded.
 * The message belongs to the client, so the calls of several threads write
 * over one another; the string this returns is the calling thread's own
 * copy, and the next call of that thread replaces it. */
const char	*nvrm_client_errmsg(const nvrm_client *cl);
int		nvrm_client_stats_get(nvrm_client *cl,
		    nvrm_client_stats *st);
int		nvrm_vaspace_info_get(nvrm_client *cl,
		    nvrm_vaspace_info *info);
int		nvrm_va_reserve(nvrm_client *cl, const nvrm_va_params *p,
		    uint64_t *va);
int		nvrm_va_release(nvrm_client *cl, uint64_t va);
/* NVRM_2.5: the end of the addresses the field of `cls` can hold for `use`
 * (2^bits, to put in nvrm_va_params.limit); NVRM_E_NOTSUP for a class or a
 * use the library has no row for (nvrm_va_limit(3)). */
int		nvrm_class_va_limit(uint32_t cls, enum nvrm_va_use use,
		    uint64_t *limit);
/* NVRM_2.5: the same for the device of the client: the class that takes the
 * address is the device's own (the host, compute or copy class of
 * nvrm_device_info), the narrowest field known when it names none. */
int		nvrm_client_va_limit(nvrm_client *cl, enum nvrm_va_use use,
		    uint64_t *limit);
int		nvrm_mem_alloc(nvrm_client *cl, const nvrm_mem_params *p,
		    nvrm_mem **memp);
int		nvrm_mem_register_user(nvrm_client *cl, void *addr,
		    uint64_t bytes, nvrm_mem **memp);
void		nvrm_mem_free(nvrm_mem *mem);
int		nvrm_mem_info_get(const nvrm_mem *mem, nvrm_mem_info *info);
int		nvrm_mem_map_gpu(nvrm_mem *mem, const nvrm_gpu_map_params *p);
int		nvrm_mem_unmap_gpu(nvrm_mem *mem, uint64_t va);
/* Unmap every GPU mapping that overlaps the range.  A mapping that only
 * partly overlaps the range is unmapped in full. */
int		nvrm_mem_unmap_gpu_range(nvrm_client *cl, uint64_t va,
		    uint64_t length);
int		nvrm_mem_map_cpu(nvrm_mem *mem, unsigned prot, void **addr);
/* Map the object for the CPU at a chosen address, or at one the library
 * picks.  An object may have more than one CPU mapping. */
int		nvrm_mem_map_cpu_at(nvrm_mem *mem,
		    const nvrm_cpu_map_params *p, void **addr);
/* Unmap the CPU mapping at this address. */
int		nvrm_mem_unmap_cpu_at(nvrm_mem *mem, uint64_t addr);
/* Replace the CPU mapping at this address with anonymous memory, in place:
 * the range stays mapped, and the driver is told to forget the mapping it
 * made.  length is 0 or the exact length of the mapping at addr: a mapping
 * is forgotten whole, so any other length, shorter or longer, is refused
 * (NVRM_E_INVAL) and the mapping is left alone. */
int		nvrm_mem_overmap_cpu(nvrm_mem *mem, uint64_t addr,
		    uint64_t length);
int		nvrm_mem_unmap_cpu(nvrm_mem *mem);
int		nvrm_mem_read(nvrm_mem *mem, uint64_t offset, void *buf,
		    size_t len);
int		nvrm_mem_write(nvrm_mem *mem, uint64_t offset, const void *buf,
		    size_t len);
int		nvrm_mem_export_fd(nvrm_mem *mem, int *fd);
int		nvrm_mem_import_fd(nvrm_client *cl, int fd, nvrm_mem **memp);
__END_DECLS

#endif /* _NVRM_MEM_H_ */
