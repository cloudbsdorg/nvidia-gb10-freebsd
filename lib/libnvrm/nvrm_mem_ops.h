/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_ops.h - the memory and VA operations of a backend.  Included only
 *   through nvrm_internal.h.
 */
#ifndef _NVRM_MEM_OPS_H_
#define _NVRM_MEM_OPS_H_

/* ---- memory and VA (nvrm_mem.c, nvrm_va.c) ------------------------------ */

typedef struct nvrm_bclient nvrm_bclient;	/* backend: one client on one GPU */
typedef struct nvrm_bmem nvrm_bmem;		/* backend: one memory object */
typedef struct nvrm_bres nvrm_bres;		/* backend: one VA reservation */

/*
 * The kinds of spare descriptor a client pre-opens.
 *
 * NVRM_DESC_MAP is the GPU's own device node (/dev/nvidiaN): a CPU mapping
 * of video memory is made on it, because the RM maps video memory through
 * the GPU's BAR aperture.
 *
 * NVRM_DESC_MAP_CTL is the control device (/dev/nvidiactl): a CPU mapping of
 * system memory is made on it, because the RM associates a system-memory
 * mapping with the control device and refuses any other descriptor
 * (NV_ERR_INVALID_ARGUMENT).  See the README, "CPU mappings".
 */
enum { NVRM_DESC_MAP = 1, NVRM_DESC_MAP_CTL, NVRM_DESC_EXPORT,
    NVRM_DESC__COUNT };

typedef struct nvrm_open_cfg {
	int		allow_map;
	unsigned	map_slots, export_slots;
} nvrm_open_cfg;

typedef struct nvrm_vainfo {
	uint64_t	base, end;
	/* The alignment and the size unit of a fixed reservation: what the RM
	 * asks of one is an address that is a multiple of the larger of its big
	 * page size and its compression page size, and a size raised to a
	 * multiple of the big page size (a power of two; 0: not known, 2 MiB is
	 * taken). */
	uint64_t	granule;
} nvrm_vainfo;

/* What the core asks for; the core has chosen the place already. */
typedef struct nvrm_balloc {
	int		kind;		/* NVRM_MEM_VRAM or NVRM_MEM_SYSMEM */
	int		place;		/* enum nvrm_place */
	uint64_t	bytes, alignment, page_size;
	uint32_t	pte_kind;	/* enum nvrm_pte_kind */
	uint32_t	compress;	/* enum nvrm_compress */
} nvrm_balloc;

/* How the CPU side of system memory is mapped, as the backend learned it
 * (the allocation asked for it, or the RM reports it for an import). */
enum { NVRM_COH_CACHED = 0, NVRM_COH_WC, NVRM_COH_UNCACHED };

/* What the backend reports back about an object. */
typedef struct nvrm_bmem_info {
	uint64_t	bytes, page_size;
	int		place;
	int		coherency;	/* NVRM_COH_*; system memory only */
	uint64_t	handle;		/* the driver's handle of the object */
	/* The page kind the object has, and the compression policy it was
	 * made with.  A request of NVRM_PTE_KIND_DEFAULT is resolved by
	 * the backend to the layout the object really has (the pitch
	 * layout).  An object this client did not allocate (registered
	 * user pages, an imported object) reports NVRM_PTE_KIND_DEFAULT
	 * and NVRM_COMPRESS_NONE: this client made no request for it. */
	uint32_t	pte_kind;	/* enum nvrm_pte_kind */
	uint32_t	compress;	/* enum nvrm_compress */
} nvrm_bmem_info;

/* What the backend needs to know about a CPU mapping it replaces: the
 * descriptor that carries it, the protection it was made with, its length
 * and the cookie the backend needs to unmap it. */
typedef struct nvrm_cmap_info {
	int		fd;
	unsigned	prot;
	uint64_t	length;
	uint64_t	cookie;
} nvrm_cmap_info;

/*
 * Every call that can fail returns an enum nvrm_error and, with a message of
 * its own, says why in err.  The core owns the bookkeeping (VA allocator,
 * lists, argument rules); a backend only talks to the GPU.  A release (unmap,
 * free) that the GPU side refuses returns an error too, so the core can keep
 * what is still held out of reuse.  A release gets owner == 0 in a fork
 * child: the backend releases its own records and does process-local work,
 * but does not act on the parent's RM client or fake GPU.
 */
/*
 * What the core asks a backend to reserve: the address the core picked, the
 * size, the alignment, and whether the address is the caller's own.
 */
struct nvrm_va_req {
	uint64_t	va;	/* the address the core picked */
	uint64_t	bytes;
	uint64_t	align;	/* a power of two, at least 4 KiB */
	int		sparse;	/* unmapped addresses read as zero */
	int		fixed;	/* the address is the caller's own */
	uint64_t	limit;	/* the reservation must end by here (0: anywhere) */
};

typedef struct nvrm_mem_ops {
	int	(*client_open)(nvrm_backend *be, nvrm_gpu *g,
		    const nvrm_open_cfg *cfg, nvrm_bclient **bc,
		    nvrm_vainfo *va, char *err, size_t errlen);
	void	(*client_close)(nvrm_bclient *bc);
	int	(*desc_open)(nvrm_bclient *bc, int kind, int *fd, char *err,
		    size_t errlen);
	/*
	 * The VA reservation.  The request carries the address the core
	 * picked (the caller's own address when req->fixed is set), and the
	 * address the backend got comes back in *vap: the RM places the VA
	 * inside the VA space, the way NVIDIA's own kernel client does, so
	 * the address we asked for is not the address we get.
	 */
	int	(*va_reserve)(nvrm_bclient *bc, const struct nvrm_va_req *req,
	    nvrm_bres **r, uint64_t *vap, char *err, size_t errlen);
	int	(*va_release)(nvrm_bres *r, int owner, char *err, size_t errlen);
	int	(*mem_alloc)(nvrm_bclient *bc, const nvrm_balloc *a,
		    nvrm_bmem **m, nvrm_bmem_info *out, char *err,
		    size_t errlen);
	int	(*mem_register)(nvrm_bclient *bc, void *addr, uint64_t bytes,
		    nvrm_bmem **m, nvrm_bmem_info *out, char *err,
		    size_t errlen);
	int	(*mem_free)(nvrm_bmem *m, int owner, char *err, size_t errlen);
	/* The local half of a release: drop the backend record of an object
	 * or of a reservation without touching device state.  The device may
	 * still be using them, so the core calls this only after the backend
	 * client closed: the objects died with the client, and only the
	 * backend records are left.  No system call, no ioctl. */
	void	(*mem_forget)(nvrm_bmem *m);
	void	(*res_forget)(nvrm_bres *r);
	int	(*map_gpu)(nvrm_bmem *m, nvrm_bres *r, uint64_t va,
		    uint64_t offset, uint64_t length, int read_only, char *err,
		    size_t errlen);
	int	(*unmap_gpu)(nvrm_bmem *m, nvrm_bres *r, uint64_t va,
		    uint64_t length, int owner, char *err, size_t errlen);
	/* The descriptor is consumed, mapped or not (the OS layer lets one
	 * descriptor carry one mapping); the core closes it on unmap.
	 * A fixed address asks for the mapping to be made at that address;
	 * 0 lets the backend pick one.
	 *
	 * A fixed address must never replace another mapping: the backend
	 * maps it atomically, so that the kernel refuses an occupied range
	 * (MAP_FIXED|MAP_EXCL) and answers NVRM_E_BUSY.  A backend that
	 * checked the range first and mapped it afterwards would let two
	 * clients take the same address. */
	int	(*map_cpu)(nvrm_bmem *m, int fd, unsigned prot, uint64_t fixed,
		    void **addr, uint64_t *cookie, char *err, size_t errlen);
	int	(*unmap_cpu)(nvrm_bmem *m, void *addr, uint64_t cookie, int owner,
		    char *err, size_t errlen);
	/* Replace the mapping at addr with anonymous memory, in place, and
	 * tell the driver to forget the mapping it made.  The range is not
	 * unmapped: the caller may map over it again at once.
	 *
	 * The backend restores the original mapping when the driver refuses
	 * to forget it, so a refused overmap leaves the range as it was.
	 * *replaced says whether the range holds anonymous memory now: a
	 * backend that could not restore says 1, and the caller then drops
	 * the record of the mapping (the range is no longer the object's). */
	int	(*overmap_cpu)(nvrm_bmem *m, const nvrm_cmap_info *cm,
		    void *addr, int *replaced, char *err, size_t errlen);
	int	(*export_fd)(nvrm_bmem *m, int fd, char *err, size_t errlen);
	int	(*import_fd)(nvrm_bclient *bc, int fd, nvrm_bmem **m,
		    nvrm_bmem_info *out, char *err, size_t errlen);
	/* The host platform (nvrm_platform.h): the memory attribute rule of a
	 * CPU mapping of video memory is the platform's. */
	const nvrm_platform *(*host)(void);
	/* NULL, or a check of each primitive CPU access (the fake traps). */
	int	(*cpu_access)(int attr, const volatile void *p, unsigned width,
		    int write);
	/* NULL, or the UVM device transport of the managed session
	 * (nvrm_managed.h).  One registration point: the table of the
	 * backend names it. */
	const struct nvrm_uvm_ops *uvm;
} nvrm_mem_ops;

/* ---- the UVM device transport (nvrm_managed.c) ------------------------- */

typedef struct nvrm_buvm nvrm_buvm;	/* backend: one UVM session */
struct nvrm_bchan;

/* The GPU a call is about: its client and its UVM processor UUID. */
typedef struct nvrm_uvm_gpu {
	nvrm_bclient	*bc;
	uint8_t		uuid[16];
} nvrm_uvm_gpu;

/* A channel and the bounds of the resources UVM may map for it. */
typedef struct nvrm_uvm_chan {
	struct nvrm_bchan *b;
	uint64_t	base, length;
} nvrm_uvm_chan;

/*
 * Every call that can fail returns an enum nvrm_error and says why in err:
 * NVRM_E_OPEN (no device node), NVRM_E_IO (the system call failed; errno is
 * in the message) or NVRM_E_RM (the module answered with an rmStatus; the
 * status is in the message).  The two are never one answer.  A step either
 * succeeds or leaves nothing behind.  node_close and mm_unbind only close
 * descriptors: owner == 0 (a fork child) closes its own copies and makes no
 * other call.  Both always release what they hold; a close(2) that failed is
 * NVRM_E_IO with the errno in err, and the descriptor is gone all the same
 * (it is not closed again).
 */
typedef struct nvrm_uvm_ops {
	int	(*gpu_uuid)(nvrm_bclient *bc, uint8_t uuid[16], char *err,
		    size_t errlen);
	int	(*node_open)(nvrm_buvm **s, char *err, size_t errlen);
	int	(*initialize)(nvrm_buvm *s, uint64_t flags, char *err,
		    size_t errlen);
	int	(*mm_bind)(nvrm_buvm *s, char *err, size_t errlen);
	int	(*gpu_register)(nvrm_buvm *s, const nvrm_uvm_gpu *g, char *err,
		    size_t errlen);
	int	(*vaspace_register)(nvrm_buvm *s, const nvrm_uvm_gpu *g,
		    char *err, size_t errlen);
	int	(*chan_register)(nvrm_buvm *s, const nvrm_uvm_gpu *g,
		    const nvrm_uvm_chan *c, char *err, size_t errlen);
	int	(*chan_unregister)(nvrm_buvm *s, const nvrm_uvm_gpu *g,
		    const nvrm_uvm_chan *c, char *err, size_t errlen);
	int	(*vaspace_unregister)(nvrm_buvm *s, const nvrm_uvm_gpu *g,
		    char *err, size_t errlen);
	int	(*gpu_unregister)(nvrm_buvm *s, const nvrm_uvm_gpu *g,
		    char *err, size_t errlen);
	/* Map the UVM descriptor at addr, offset equal to addr, without
	 * replacing a mapping (MAP_FIXED | MAP_EXCL: an occupied range is
	 * NVRM_E_BUSY).  *got is the address the mapping has. */
	int	(*range_map)(nvrm_buvm *s, uint64_t addr, uint64_t bytes,
		    uint64_t *got, char *err, size_t errlen);
	int	(*range_unmap)(nvrm_buvm *s, uint64_t addr, uint64_t bytes,
		    char *err, size_t errlen);
	int	(*mm_unbind)(nvrm_buvm *s, int owner, char *err, size_t errlen);
	int	(*node_close)(nvrm_buvm *s, int owner, char *err, size_t errlen);
} nvrm_uvm_ops;

extern const nvrm_uvm_ops nvrm_fake_uvm_ops;
extern const nvrm_uvm_ops nvrm_rm_uvm_ops;

/*
 * The operations every memory backend provides under the same names: a backend
 * with prefix p defines p_client_open, p_client_close and so on.  The list is
 * kept once, in NVRM_MEM_OPS_LIST: NVRM_MEM_OPS_COMMON(p) is the entries of
 * the backend's table, NVRM_MEM_OPS_DECLARE(p) the declarations of its
 * functions with the types of the table's members (in the backend's private
 * header).  A table is { NVRM_MEM_OPS_COMMON(p) .cpu_access = ... }.  A new
 * operation is added once and no backend can forget it.
 */
#define NVRM_MEM_OPS_LIST(X, p)						\
	X(p, client_open) \
	X(p, client_close) \
	X(p, desc_open) \
	X(p, va_reserve) \
	X(p, va_release) \
	X(p, mem_alloc) \
	X(p, mem_register) \
	X(p, mem_free) \
	X(p, mem_forget) \
	X(p, res_forget) \
	X(p, map_gpu) \
	X(p, unmap_gpu) \
	X(p, map_cpu) \
	X(p, unmap_cpu) \
	X(p, overmap_cpu) \
	X(p, export_fd) \
	X(p, import_fd) \
	X(p, host)

/* The entries end in a comma: a table puts none after the macro. */
#define NVRM_MEM_OP_ENTRY(p, op)	.op = p##_##op,
#define NVRM_MEM_OPS_COMMON(p)	NVRM_MEM_OPS_LIST(NVRM_MEM_OP_ENTRY, p)

#define NVRM_MEM_OP_DECLARE(p, op)					\
	extern __typeof__(*((nvrm_mem_ops *)0)->op) p##_##op
#define NVRM_MEM_OP_DECLARE_ENTRY(p, op)	NVRM_MEM_OP_DECLARE(p, op);
#define NVRM_MEM_OPS_DECLARE(p)	NVRM_MEM_OPS_LIST(NVRM_MEM_OP_DECLARE_ENTRY, p)

#endif /* _NVRM_MEM_OPS_H_ */
