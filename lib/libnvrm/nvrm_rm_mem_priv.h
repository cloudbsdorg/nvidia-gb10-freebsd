/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_priv.h - what the files of the RM memory backend share
 * (nvrm_rm_mem*.c); the design of the backend follows, from the file they
 * were split out of.
 *
 * nvrm_rm_mem.c - the RM backend's memory and VA calls (Track #2419).  Like
 * nvrm_rm.c it speaks only the RM escape ioctls of the
 * NVIDIA kernel module, with structures and constants from NVIDIA's
 * open-gpu-kernel-modules 580.178.04 (MIT).  No foreign-OS layer is involved.
 *
 * One nvrm_client is one RM session of its own (a new /dev/nvidiactl
 * descriptor and RM client, opened the same way enumeration does it), with
 * only this GPU attached, one NV01_DEVICE_0 and one FERMI_VASPACE_A:
 *
 *   VA reservation   NV50_MEMORY_VIRTUAL, the RM places it inside the VA
 *                    space and answers with the address it chose (sparse
 *                    with NVOS32_ALLOC_FLAGS_SPARSE); a fixed address is
 *                    the caller's own, and the RM refuses it when it is
 *                    outside the space
 *   VRAM             NV01_MEMORY_LOCAL_USER, location video memory, write
 *                    combined
 *   system memory    NV01_MEMORY_SYSTEM, location PCI, cached
 *   user pages       NV01_MEMORY_SYSTEM_OS_DESCRIPTOR, a virtual address
 *   GPU map          NV_ESC_RM_MAP_MEMORY_DMA at a fixed DMA offset
 *   CPU map          NV_ESC_RM_MAP_MEMORY with the descriptor the mapping is
 *                    made on, then mmap(2) of that descriptor.  The OS layer
 *                    keeps one mapping context per descriptor
 *                    (nvidia_mmap_dev_single), so every CPU mapping consumes
 *                    one descriptor; the core keeps spares for capability mode.
 *                    The descriptor's kind follows the memory: a video-memory
 *                    mapping is made on /dev/nvidiaN (the RM maps it through
 *                    the GPU's BAR aperture), a system-memory mapping on
 *                    /dev/nvidiactl, because the RM associates a
 *                    system-memory mapping with the control device and
 *                    refuses any other descriptor with NV_ERR_INVALID_ARGUMENT
 *                    (nvrm_internal.h, NVRM_DESC_MAP).
 *   export / import  NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD with the
 *                    descriptor of a second /dev/nvidiactl (the spare), and
 *                    ..._IMPORT_OBJECT_FROM_FD on the receiving client
 *
 * The CPU attribute of a mapping is the OS layer's decision (the README,
 * "Memory
 * attributes on arm64"); this file asks for write-combined video memory and
 * cached system memory and the core applies the rule to what it reports.
 *
 * Fork: the core refuses calls from a child that would act on the parent's
 * objects, and passes an owner flag to backend releases so they drop only
 * child-local records.  The RM client itself is still freed only by its owner
 * (nvrm_rm_owner).
 */
#ifndef NVRM_RM_MEM_PRIV_H
#define NVRM_RM_MEM_PRIV_H

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"

#define IOC_MAP_MEMORY		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_MAP_MEMORY, \
				    nv_ioctl_nvos33_parameters_with_fd)
#define IOC_UNMAP_MEMORY	_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_UNMAP_MEMORY, \
				    NVOS34_PARAMETERS)
#define IOC_MAP_DMA		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_MAP_MEMORY_DMA, \
				    NVOS46_PARAMETERS)
#define IOC_UNMAP_DMA		_IOWR(NV_IOCTL_MAGIC, \
				    NV_ESC_RM_UNMAP_MEMORY_DMA, \
				    NVOS47_PARAMETERS)

#define DEVICE_PATH_FMT		"/dev/nvidia%u"
#define OWNER_ID		0x6e76726du	/* "nvrm" */

struct nvrm_bres {
	nvrm_bclient	*c;
	NvHandle	h;
	struct nvrm_bres *next;		/* in nvrm_bclient.res */
	struct nvrm_bres **pprev;	/* what points here: NULL when not listed */
};

struct nvrm_bmem {
	nvrm_bclient	*c;
	NvHandle	h;
	uint64_t	bytes;
	int		place;
};

/* What the RM says about the page size of an object.  The three answers
 * need three different words, so they are kept apart. */
enum page_answer {
	PAGE_ANSWER_SIZED,	/* the RM named a size */
	PAGE_ANSWER_NO_SIZE,	/* the RM named no size */
	PAGE_ANSWER_NO_QUERY	/* the RM has no page size query */
};

typedef struct surface_raw {
	uint64_t	bytes;
	NvU32		attr, space;
} surface_raw;

/* The page size of an object, as the RM reports it. */
struct page_size {
	uint64_t	bytes;
	enum page_answer answer;
};

/* The system call table in use (nvrm_rm_call.c). */
static inline const nvrm_rm_sys *
nvrm_rmm_sys(void)
{
	return (nvrm_rm_get_sys());
}

void	nvrm_rmm_res_link(nvrm_bclient *c, nvrm_bres *r);
void	nvrm_rmm_res_unlink(nvrm_bres *r);
int	nvrm_rmm_client_open(nvrm_backend *be, nvrm_gpu *g,
	    const nvrm_open_cfg *cfg, nvrm_bclient **bcp, nvrm_vainfo *va,
	    char *err, size_t errlen);
void	nvrm_rmm_client_close(nvrm_bclient *c);
int	nvrm_rmm_desc_open(nvrm_bclient *c, int kind, int *fd, char *err,
	    size_t errlen);
int	nvrm_rmm_free_object(nvrm_bclient *c, NvHandle h, int owner,
	    const char *what, char *err, size_t errlen);
void	nvrm_rmm_fill_alloc(NV_MEMORY_ALLOCATION_PARAMS *p, uint64_t bytes);
int	nvrm_rmm_va_reserve(nvrm_bclient *c, const struct nvrm_va_req *req,
	    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen);
int	nvrm_rmm_va_release(nvrm_bres *r, int owner, char *err,
	    size_t errlen);
void	nvrm_rmm_res_forget(nvrm_bres *r);
int	nvrm_rmm_page_size_attrs(uint64_t ps, NvU32 *attr, NvU32 *attr2);
uint64_t	nvrm_rmm_page_size_of(NvU32 attr, NvU32 attr2);
int	nvrm_rmm_page_size_known(uint64_t ps);
NvU32	nvrm_rmm_pte_kind_attr(uint32_t kind);
NvU32	nvrm_rmm_compress_attr(uint32_t compress);
int	nvrm_rmm_surface_query(nvrm_bclient *c, NvHandle h,
	    surface_raw *out, char *err, size_t errlen);
int	nvrm_rmm_alloc_page_size(nvrm_bclient *c, NvHandle h, NvU32 attr,
	    struct page_size *ps, char *err, size_t errlen);
int	nvrm_rmm_surface_info(nvrm_bclient *c, NvHandle h,
	    nvrm_bmem_info *out, char *err, size_t errlen);
int	nvrm_rmm_mem_alloc(nvrm_bclient *c, const nvrm_balloc *a,
	    nvrm_bmem **mp, nvrm_bmem_info *out, char *err, size_t errlen);
int	nvrm_rmm_mem_register(nvrm_bclient *c, void *addr, uint64_t bytes,
	    nvrm_bmem **mp, nvrm_bmem_info *out, char *err, size_t errlen);
int	nvrm_rmm_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen);
void	nvrm_rmm_mem_forget(nvrm_bmem *m);
int	nvrm_rmm_map_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va,
	    uint64_t offset, uint64_t length, int read_only, char *err,
	    size_t errlen);
int	nvrm_rmm_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va,
	    uint64_t length, int owner, char *err, size_t errlen);
int	nvrm_rmm_map_cpu(nvrm_bmem *m, int fd, unsigned prot,
	    uint64_t fixed, void **addr, uint64_t *cookie, char *err,
	    size_t errlen);
int	nvrm_rmm_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie,
	    int owner, char *err, size_t errlen);
int	nvrm_rmm_overmap_cpu(nvrm_bmem *m, const nvrm_cmap_info *cm,
	    void *addr, int *replaced, char *err, size_t errlen);
int	nvrm_rmm_export_fd(nvrm_bmem *m, int fd, char *err, size_t errlen);
int	nvrm_rmm_import_fd(nvrm_bclient *c, int fd, nvrm_bmem **mp,
	    nvrm_bmem_info *out, char *err, size_t errlen);
int	nvrm_rmm_host_arm64(void);

#endif
