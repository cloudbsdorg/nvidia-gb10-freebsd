/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem.c - the RM backend's memory and VA calls (Track #2419).  Like nvrm_rm.c it speaks only the RM escape ioctls of the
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
 * The CPU attribute of a mapping is the OS layer's decision (the README, "Memory
 * attributes on arm64"); this file asks for write-combined video memory and
 * cached system memory and the core applies the rule to what it reports.
 *
 * Fork: the core refuses calls from a child that would act on the parent's
 * objects, and passes an owner flag to backend releases so they drop only
 * child-local records.  The RM client itself is still freed only by its owner
 * (nvrm_rm_owner).
 */
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvmisc.h>
#include <nv-unix-nvos-params-wrappers.h>
#include <class/cl003e.h>
#include <class/cl0040.h>
#include <class/cl0070.h>
#include <class/cl0071.h>
#include <class/cl0080.h>
#include <class/cl50a0.h>
#include <class/cl90f1.h>
#include <ctrl/ctrl0000/ctrl0000client.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0000/ctrl0000unix.h>
#include <ctrl/ctrl0041.h>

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

/* A record joins the client's list. */
static void
res_link(nvrm_bclient *c, nvrm_bres *r)
{
	r->next = c->res;
	if (c->res != NULL)
		c->res->pprev = &r->next;
	r->pprev = &c->res;
	c->res = r;
}

/* A record leaves the list it is in; one that is in none (the client closed
 * and let go of its list) is left as it is.  No walk: what points at the
 * record is known, so a record that is not listed cannot be searched for. */
static void
res_unlink(nvrm_bres *r)
{
	if (r->pprev == NULL)
		return;
	*r->pprev = r->next;
	if (r->next != NULL)
		r->next->pprev = r->pprev;
	r->next = NULL;
	r->pprev = NULL;
}

struct nvrm_bmem {
	nvrm_bclient	*c;
	NvHandle	h;
	uint64_t	bytes;
	int		place;
};

#define SYS	(nvrm_rm_get_sys())

/* Say what failed: an RM status, or the system call. */
int
nvrm_rmm_status_fail(char *err, size_t errlen, const char *what, NvU32 st)
{
	if (st == IOCTL_FAILED) {
		snprintf(err, errlen, "%s: the system call failed: %s", what,
		    strerror(errno));
		return (NVRM_E_IO);
	}
	snprintf(err, errlen, "%s failed (RM status 0x%x)", what,
	    (unsigned)st);
	return (NVRM_E_RM);
}

/* ---- client -------------------------------------------------------------- */

static int
attach_one(nvrm_backend *s, uint32_t id, char *err, size_t errlen)
{
	NV0000_CTRL_GPU_ATTACH_IDS_PARAMS a;
	NvU32 ids[1] = { id };
	unsigned i;
	NvU32 st;

	if (SYS->ioctl(s->fd, IOC_ATTACH(1), ids) != 0) {
		snprintf(err, errlen, "NV_ESC_ATTACH_GPUS_TO_FD failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	memset(&a, 0, sizeof(a));
	for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
		a.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
	a.gpuIds[0] = id;
	st = nvrm_rm_control(s, s->client, NV0000_CTRL_CMD_GPU_ATTACH_IDS, &a,
	    sizeof(a));
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV0000_CTRL_CMD_GPU_ATTACH_IDS", st));
}

static int
alloc_device_and_vaspace(nvrm_bclient *c, uint32_t id, nvrm_vainfo *va,
    char *err, size_t errlen)
{
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info;
	NV0080_ALLOC_PARAMETERS dp;
	NV_VASPACE_ALLOCATION_PARAMETERS vp;
	nvrm_backend *s = c->s;
	NvU32 st;

	memset(&info, 0, sizeof(info));
	info.gpuId = id;
	st = nvrm_rm_control(s, s->client, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2,
	    &info, sizeof(info));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2", st));
	memset(&dp, 0, sizeof(dp));
	dp.deviceId = info.deviceInstance;
	dp.vaMode = NV_DEVICE_ALLOCATION_VAMODE_MULTIPLE_VASPACES;
	c->device = nvrm_rm_new_handle(s);
	st = nvrm_rm_alloc(s, s->client, &c->device, NV01_DEVICE_0, &dp,
	    sizeof(dp));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen, "NV01_DEVICE_0 allocation",
		    st));
	memset(&vp, 0, sizeof(vp));
	vp.index = NV_VASPACE_ALLOCATION_INDEX_GPU_NEW;
	vp.flags = NV_VASPACE_ALLOCATION_FLAGS_NONE;
	c->vaspace = nvrm_rm_new_handle(s);
	st = nvrm_rm_alloc(s, c->device, &c->vaspace, FERMI_VASPACE_A, &vp,
	    sizeof(vp));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen, "FERMI_VASPACE_A allocation",
		    st));
	/* On output vaSize is the VA limit plus one, not a length: nvos.h,
	 * NV_VASPACE_ALLOCATION_PARAMETERS, "This corresponds to the
	 * VA_LIMIT + 1, so the usable size is (vaSize - vaBase)". */
	if (vp.vaSize == 0 || vp.vaBase >= vp.vaSize) {
		snprintf(err, errlen, "the RM reported an empty VA space");
		return (NVRM_E_RM);
	}
	va->base = vp.vaBase;
	va->end = vp.vaSize;
	c->va_base = vp.vaBase;
	c->va_end = vp.vaSize;
	return (NVRM_OK);
}

/* The calls a client needs after the limit: one list, the CPU mapping
 * escapes last (SESSION_CPU_MAP of them), kept only with the opt-in.  A new
 * escape goes above them, and both kinds of client get it. */
#define SESSION_CPU_MAP	2
static const unsigned long session_ioctls[] = {
	IOC_RM_ALLOC, IOC_RM_CONTROL, IOC_RM_FREE, IOC_MAP_DMA, IOC_UNMAP_DMA,
	/* CPU mapping: */
	IOC_MAP_MEMORY, IOC_UNMAP_MEMORY
};

static int
limit_session(nvrm_backend *s, int allow_map)
{
	return (nvrm_cap_limit_fd(s->fd, session_ioctls,
	    nitems(session_ioctls) - (allow_map ? 0 : SESSION_CPU_MAP)));
}

static int
rmm_client_open(nvrm_backend *be, nvrm_gpu *g, const nvrm_open_cfg *cfg,
    nvrm_bclient **bcp, nvrm_vainfo *va, char *err, size_t errlen)
{
	nvrm_bclient *c;
	int rc;

	(void)be;
	if (cfg->allow_map && !g->have_card) {
		snprintf(err, errlen, "the OS layer did not report the "
		    "device node of this GPU, so nothing can be mapped by the "
		    "CPU; open without NVRM_OPEN_ALLOW_MAP to use GPU mappings "
		    "only");
		return (NVRM_E_NOTSUP);
	}
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	rc = nvrm_rm_open(&c->s, err, errlen);
	if (rc != NVRM_OK) {
		free(c);
		return (rc);
	}
	c->have_minor = g->have_card;
	c->minor = g->card.minor_number;
	rc = attach_one(c->s, g->id, err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_device_and_vaspace(c, g->id, va, err, errlen);
	if (rc == NVRM_OK && limit_session(c->s, cfg->allow_map) != NVRM_OK) {
		snprintf(err, errlen, "cannot limit the descriptors for "
		    "capability mode");
		rc = NVRM_E_CAPSICUM;
	}
	if (rc != NVRM_OK) {
		nvrm_rm_close(c->s);
		free(c);
		return (rc);
	}
	*bcp = c;
	return (NVRM_OK);
}

static void
rmm_client_close(nvrm_bclient *c)
{
	/* The channel backend's own objects (the subdevice and the usermode
	 * object) go back to the RM first. */
	nvrm_rm_chan_client_close(c);
	/* The reservation records are the core's to forget: it forgets the
	 * ones it released, the ones the RM refused and the one it deferred
	 * to this close.  The RM objects themselves go with the client.  The
	 * records that are left let go of the list, which is about to go: a
	 * forget after the close must not write into it. */
	while (c->res != NULL) {
		nvrm_bres *r = c->res;

		res_unlink(r);
		r->c = NULL;
	}
	nvrm_rm_close(c->s);
	free(c);
}

/* The spare descriptors: a mapping one is /dev/nvidiaN, a control-device
 * mapping one is another /dev/nvidiactl, an export one is another
 * /dev/nvidiactl.  Each is limited at once to what it is for. */
static int
rmm_desc_open(nvrm_bclient *c, int kind, int *fd, char *err, size_t errlen)
{
	char path[32];
	const char *p = NVRM_CTL_PATH;

	if (kind == NVRM_DESC_MAP) {
		snprintf(path, sizeof(path), DEVICE_PATH_FMT, c->minor);
		p = path;
	}
	*fd = SYS->open(p, O_RDWR | O_CLOEXEC);
	if (*fd < 0) {
		snprintf(err, errlen, "cannot open %s: %s", p, strerror(errno));
		return (NVRM_E_OPEN);
	}
	if (nvrm_cap_limit_desc(*fd, kind) != NVRM_OK) {
		SYS->close(*fd);
		snprintf(err, errlen, "cannot limit %s for capability mode", p);
		return (NVRM_E_CAPSICUM);
	}
	return (NVRM_OK);
}

/* ---- VA ------------------------------------------------------------------ */

static void
fill_alloc(NV_MEMORY_ALLOCATION_PARAMS *p, uint64_t bytes)
{
	memset(p, 0, sizeof(*p));
	p->owner = OWNER_ID;
	p->type = NVOS32_TYPE_IMAGE;
	p->size = bytes;
}

/*
 * The VA reservation.
 *
 * The RM places the address, the way NVIDIA's own kernel client does
 * (nv_gpu_ops.c:4998-5060: no fixed address, the RM's own range, and the
 * address it chose comes back in the params, which the client reads as
 * memAllocParams.offset).  We pass the range the VA space's own limits make
 * up, as the RM reported them: the RM clips it to the limits it holds and
 * places the VA inside (vaspaceFillAllocParams_IMPL, vaspace.c:88-104).
 *
 * A fixed address is what the caller asked for, and the RM refuses it when
 * it is outside the space: the low part of a space is reserved (0 is always
 * reserved to represent NULL pointers, nvos.h,
 * NV_VASPACE_ALLOCATION_PARAMETERS, "vaBase"), so a fixed range that leaves
 * the space is not a valid placement.  That is what the board's RM said
 * about our own request of boot 6: "virtmemAllocResources: VA Space alloc
 * failed! Status Code: 0x1f Size: 0x400000 RangeLo: 0x0, RangeHi: 0x3fffff"
 * (the status the client sees is NV_ERR_INSUFFICIENT_RESOURCES, 0x1a).
 *
 * No page size is named: the RM then keeps its own set of page sizes (the
 * mask it reported, 0x211000: 4 KiB, 64 KiB and 2 MiB), and the pages of
 * what is mapped there are the ones the mapping asks for.
 */
static int
rmm_va_reserve(nvrm_bclient *c, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	NV_MEMORY_ALLOCATION_PARAMS p;
	nvrm_bres *r;
	NvU32 st;

	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	fill_alloc(&p, req->bytes);
	p.flags = NVOS32_ALLOC_FLAGS_VIRTUAL |
	    (req->sparse ? NVOS32_ALLOC_FLAGS_SPARSE : 0);
	if (req->fixed) {
		p.flags |= NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE;
		p.offset = req->va;
	} else {
		/* The range the VA may take: the space's own limits. */
		p.flags |= NVOS32_ALLOC_FLAGS_USE_BEGIN_END;
		p.rangeLo = c->va_base;
		p.rangeHi = c->va_end - 1;
	}
	/* The alignment the caller asked for is a hint: the RM raises it to
	 * its own policy (the largest page size and the compression page
	 * size), and only a hint leaves the RM free to do that. */
	p.alignment = req->align;
	p.flags |= NVOS32_ALLOC_FLAGS_ALIGNMENT_HINT;
	p.hVASpace = c->vaspace;
	r->c = c;
	r->h = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_alloc(c->s, c->device, &r->h, NV50_MEMORY_VIRTUAL, &p,
	    sizeof(p));
	if (st != NV_OK) {
		free(r);
		return (nvrm_rmm_status_fail(err, errlen, "NV50_MEMORY_VIRTUAL "
		    "allocation", st));
	}
	res_link(c, r);
	*rp = r;
	/* The RM's answer: the address it placed the VA at. */
	*vap = p.offset;
	return (NVRM_OK);
}

/* Free an RM object, or only acknowledge the child's local record release. */
static int
free_object(nvrm_bclient *c, NvHandle h, int owner, const char *what,
    char *err, size_t errlen)
{
	NvU32 st;

	if (!owner)
		return (NVRM_OK);
	st = nvrm_rm_free(c->s, c->device, h);
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen, what, st));
}

/* On a refusal the reservation is kept, so the core can retry it. */
static int
rmm_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	int rc;

	rc = free_object(r->c, r->h, owner, "freeing the VA reservation", err,
	    errlen);
	if (rc != NVRM_OK)
		return (rc);
	res_unlink(r);
	free(r);
	return (NVRM_OK);
}

/* ---- memory -------------------------------------------------------------- */

/*
 * Page sizes and the RM's attribute fields: one table, used both ways.  The
 * big page is 64 KiB on every GPU generation that has huge pages (nvos.h,
 * NVOS32_ATTR_PAGE_SIZE), which the chip family table's page sizes imply; the
 * huge page is chosen by ATTR2.
 */
static const struct page_attr {
	uint64_t	bytes;
	NvU32		size, huge;	/* NVOS32_ATTR_PAGE_SIZE_*, ATTR2 _HUGE_* */
} page_attrs[] = {
	{ 4096, NVOS32_ATTR_PAGE_SIZE_4KB, 0 },
	{ 65536, NVOS32_ATTR_PAGE_SIZE_BIG, 0 },
	{ 2097152, NVOS32_ATTR_PAGE_SIZE_HUGE, NVOS32_ATTR2_PAGE_SIZE_HUGE_2MB },
	{ 536870912, NVOS32_ATTR_PAGE_SIZE_HUGE,
	    NVOS32_ATTR2_PAGE_SIZE_HUGE_512MB },
};

/* What the RM says about the page size of an object.  The three answers
 * need three different words, so they are kept apart. */
enum page_answer {
	PAGE_ANSWER_SIZED,	/* the RM named a size */
	PAGE_ANSWER_NO_SIZE,	/* the RM named no size */
	PAGE_ANSWER_NO_QUERY	/* the RM has no page size query */
};

static int
page_size_attrs(uint64_t ps, NvU32 *attr, NvU32 *attr2)
{
	unsigned i;

	for (i = 0; i < nitems(page_attrs); i++)
		if (page_attrs[i].bytes == ps) {
			*attr = FLD_SET_DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
			    page_attrs[i].size, *attr);
			*attr2 = FLD_SET_DRF_NUM(OS32, _ATTR2,
			    _PAGE_SIZE_HUGE, page_attrs[i].huge, *attr2);
			return (NVRM_OK);
		}
	return (NVRM_E_NOTSUP);
}

/* The page size the attribute fields name; 0 when they do not name one
 * (DEFAULT, or a huge size the table does not have). */
static uint64_t
page_size_of(NvU32 attr, NvU32 attr2)
{
	NvU32 size = DRF_VAL(OS32, _ATTR, _PAGE_SIZE, attr);
	NvU32 huge = DRF_VAL(OS32, _ATTR2, _PAGE_SIZE_HUGE, attr2);
	unsigned i;

	for (i = 0; i < nitems(page_attrs); i++)
		if (page_attrs[i].size == size &&
		    (size != NVOS32_ATTR_PAGE_SIZE_HUGE ||
		    page_attrs[i].huge == huge))
			return (page_attrs[i].bytes);
	return (0);
}

/* Is this a page size the library can check a mapping against?  A size the
 * table does not have is refused, never used. */
static int
page_size_known(uint64_t ps)
{
	unsigned i;

	/* Time: O(the sizes the table has).  Space: O(1). */
	for (i = 0; i < nitems(page_attrs); i++)
		if (page_attrs[i].bytes == ps)
			return (1);
	return (0);
}

/*
 * The page size the attribute word of a surface info names.  This is the
 * allocation path only: the surface info of an imported object names the
 * import and not the pages, so its word must never be read as a page size.
 * Surface info reports the ATTR word only, not ATTR2, so a huge page is
 * 2 MiB or 512 MiB: 2 MiB is reported, the granularity every huge-page
 * object has.  A mapping that fits 2 MiB but not a 512 MiB object's pages
 * is refused by the RM (NVRM_E_RM), never made wrong.  DEFAULT names no
 * size at all; the caller asks the RM then.
 */
static int
import_page_size(NvU32 attr, uint64_t *ps)
{
	switch (DRF_VAL(OS32, _ATTR, _PAGE_SIZE, attr)) {
	case NVOS32_ATTR_PAGE_SIZE_4KB:
		*ps = 4096;
		return (NVRM_OK);
	case NVOS32_ATTR_PAGE_SIZE_BIG:
		*ps = 65536;
		return (NVRM_OK);
	case NVOS32_ATTR_PAGE_SIZE_HUGE:
		*ps = 2097152;
		return (NVRM_OK);
	default:
		return (NVRM_E_NOTSUP);
	}
}

/* The CPU side of imported system memory, from the coherency the RM keeps. */
static int
import_coherency(NvU32 attr)
{
	switch (DRF_VAL(OS32, _ATTR, _COHERENCY, attr)) {
	case NVOS32_ATTR_COHERENCY_CACHED:
	case NVOS32_ATTR_COHERENCY_WRITE_BACK:
		return (NVRM_COH_CACHED);
	case NVOS32_ATTR_COHERENCY_WRITE_COMBINE:
		return (NVRM_COH_WC);
	default:		/* uncached, write-through, write-protect */
		return (NVRM_COH_UNCACHED);
	}
}

/* The page kind of an allocation: the format of the pages the GPU builds
 * for it.  The default is the pitch layout every generation supports. */
static NvU32
pte_kind_attr(uint32_t kind)
{
	switch (kind) {
	case NVRM_PTE_KIND_PITCH:
		return (DRF_DEF(OS32, _ATTR, _FORMAT, _PITCH));
	case NVRM_PTE_KIND_BLOCK_LINEAR:
		return (DRF_DEF(OS32, _ATTR, _FORMAT, _BLOCK_LINEAR));
	case NVRM_PTE_KIND_SWIZZLED:
		return (DRF_DEF(OS32, _ATTR, _FORMAT, _SWIZZLED));
	default:
		return (DRF_DEF(OS32, _ATTR, _FORMAT, _PITCH));
	}
}

/* Whether an allocation may be compressed. */
static NvU32
compress_attr(uint32_t compress)
{
	switch (compress) {
	case NVRM_COMPRESS_REQUIRED:
		return (DRF_DEF(OS32, _ATTR, _COMPR, _REQUIRED));
	case NVRM_COMPRESS_ANY:
		return (DRF_DEF(OS32, _ATTR, _COMPR, _ANY));
	default:
		return (DRF_DEF(OS32, _ATTR, _COMPR, _NONE));
	}
}

typedef struct surface_raw {
	uint64_t	bytes;
	NvU32		attr, space;
} surface_raw;

/* Query without interpreting DEFAULT, so allocation can tell it from an RM
 * control failure without looking at an error message. */
static int
surface_query(nvrm_bclient *c, NvHandle h, surface_raw *out, char *err,
    size_t errlen)
{
	NV0041_CTRL_GET_SURFACE_INFO_PARAMS p;
	NV0041_CTRL_SURFACE_INFO list[4];
	NvU32 st;

	memset(list, 0, sizeof(list));
	list[0].index = NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_SIZE_LO;
	list[1].index = NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_SIZE_HI;
	list[2].index = NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_ATTR;
	list[3].index = NV0041_CTRL_SURFACE_INFO_INDEX_ADDR_SPACE_TYPE;
	memset(&p, 0, sizeof(p));
	p.surfaceInfoListSize = 4;
	p.surfaceInfoList = NV_PTR_TO_NvP64(list);
	st = nvrm_rm_control(c->s, h, NV0041_CTRL_CMD_GET_SURFACE_INFO, &p,
	    sizeof(p));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0041_CTRL_CMD_GET_SURFACE_INFO", st));
	out->bytes = (uint64_t)list[1].data << 32 | list[0].data;
	out->attr = list[2].data;
	out->space = list[3].data;
	return (NVRM_OK);
}

/* The page size of an object, as the RM reports it. */
struct page_size {
	uint64_t	bytes;
	enum page_answer answer;
};

/*
 * The page size of an object, as the RM's own query answers it.  The query
 * is the only authority for an imported object: the surface info of an
 * import names the import and not the pages, so its attribute word must
 * never be read as a page size.  The answer comes in three shapes and each
 * is kept apart, because they need different words: the RM named a size,
 * it named none, or it has no such query at all.
 */
static int
query_page_size(nvrm_bclient *c, NvHandle h, struct page_size *ps, char *err,
    size_t errlen)
{
	NV0041_CTRL_GET_MEM_PAGE_SIZE_PARAMS p;
	NvU32 st;

	ps->bytes = 0;
	ps->answer = PAGE_ANSWER_NO_SIZE;
	memset(&p, 0, sizeof(p));
	st = nvrm_rm_control(c->s, h, NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE, &p,
	    sizeof(p));
	if (st == NV_ERR_NOT_SUPPORTED) {
		/* An RM without that query names no size either. */
		ps->answer = PAGE_ANSWER_NO_QUERY;
		return (NVRM_OK);
	}
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE", st));
	ps->bytes = p.pageSize;
	ps->answer = ps->bytes != 0 ? PAGE_ANSWER_SIZED :
	    PAGE_ANSWER_NO_SIZE;
	return (NVRM_OK);
}

/*
 * The page size of an object this client allocated: the attribute word
 * names it when it names one, else the RM is asked for it.
 */
static int
alloc_page_size(nvrm_bclient *c, NvHandle h, NvU32 attr, struct page_size *ps,
    char *err, size_t errlen)
{
	ps->bytes = 0;
	ps->answer = PAGE_ANSWER_NO_SIZE;
	if (import_page_size(attr, &ps->bytes) == NVRM_OK) {
		ps->answer = PAGE_ANSWER_SIZED;
		return (NVRM_OK);
	}
	return (query_page_size(c, h, ps, err, errlen));
}

/*
 * Refuse an object whose page size the library cannot use.  Every answer
 * gets its own words: an object is not malformed when the page size is
 * what the library cannot check a mapping against, and the message says
 * which size was reported, so the reader is not sent to replace a valid
 * object over a page size.
 */
static int
page_size_refused(const struct page_size *ps, const char *what, char *err,
    size_t errlen)
{
	if (ps->answer == PAGE_ANSWER_NO_QUERY) {
		snprintf(err, errlen, "the RM does not support "
		    "NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE, so the page size of "
		    "%s cannot be known: an RM that supports the query is "
		    "required", what);
		return (NVRM_E_NOTSUP);
	}
	if (ps->answer == PAGE_ANSWER_NO_SIZE) {
		snprintf(err, errlen, "the RM did not report a page size for "
		    "%s, so its mappings cannot be checked", what);
		return (NVRM_E_NOTSUP);
	}
	if (!page_size_known(ps->bytes)) {
		snprintf(err, errlen, "the RM reported an unsupported page "
		    "size of %ju bytes for %s: this library does not support "
		    "that page size", (uintmax_t)ps->bytes, what);
		return (NVRM_E_NOTSUP);
	}
	return (NVRM_OK);
}

/* Size, page size, place and CPU coherency of an imported object. */
static int
surface_info(nvrm_bclient *c, NvHandle h, nvrm_bmem_info *out, char *err,
    size_t errlen)
{
	surface_raw raw;
	struct page_size ps;
	int rc;

	rc = surface_query(c, h, &raw, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	out->bytes = raw.bytes;
	/*
	 * The page size of an imported object: the RM's own query is the
	 * only authority for it.  The attribute word of the surface info
	 * names the import and not the pages, so it never answers.
	 */
	rc = query_page_size(c, h, &ps, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	rc = page_size_refused(&ps, "the imported object", err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	out->page_size = ps.bytes;
	out->coherency = import_coherency(raw.attr);
	/* An imported object was made elsewhere: this client made no
	 * request for it, so it reports no page kind and no compression
	 * policy of its own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	/* ctrl0041.h, NV0041_CTRL_SURFACE_INFO_INDEX_ADDR_SPACE_TYPE: "Returned
	 * values are described by NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE". */
	if (raw.space == NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_VIDMEM)
		out->place = NVRM_PLACE_VIDMEM;
	else if (raw.space == NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_SYSMEM)
		out->place = NVRM_PLACE_SYSMEM;
	else {
		snprintf(err, errlen, "the imported object is neither video "
		    "nor system memory");
		return (NVRM_E_RM);
	}
	return (NVRM_OK);
}

/* Hand a just-allocated object back to the RM and drop its record. */
static void
give_back(nvrm_bclient *c, nvrm_bmem *m)
{
	(void)nvrm_rm_free(c->s, c->device, m->h);
	free(m);
}

static int
rmm_mem_alloc(nvrm_bclient *c, const nvrm_balloc *a, nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	NV_MEMORY_ALLOCATION_PARAMS p;
	nvrm_bmem *m;
	surface_raw surface;
	struct page_size ps;
	NvU32 st, cls;
	uint64_t got;
	int vid = a->place == NVRM_PLACE_VIDMEM;
	int rc;

	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	fill_alloc(&p, a->bytes);
	p.attr = pte_kind_attr(a->pte_kind) | compress_attr(a->compress) |
	    (vid ? DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
		DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE) :
		DRF_DEF(OS32, _ATTR, _LOCATION, _PCI) |
		DRF_DEF(OS32, _ATTR, _COHERENCY, _CACHED));
	if (page_size_attrs(a->page_size, &p.attr, &p.attr2) != NVRM_OK) {
		free(m);
		snprintf(err, errlen, "a page size of %ju bytes cannot be "
		    "asked of the RM", (uintmax_t)a->page_size);
		return (NVRM_E_NOTSUP);
	}
	if (a->alignment != 0) {
		p.flags |= NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE;
		p.alignment = a->alignment;
	}
	cls = vid ? NV01_MEMORY_LOCAL_USER : NV01_MEMORY_SYSTEM;
	m->c = c;
	m->h = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_alloc(c->s, c->device, &m->h, cls, &p, sizeof(p));
	if (st != NV_OK) {
		free(m);
		return (nvrm_rmm_status_fail(err, errlen, vid ? "video memory "
		    "allocation" : "system memory allocation", st));
	}
	/* attr and attr2 are IN/OUT: the RM writes back what it allocated.
	 * DEFAULT names no size, so ask the RM for the page size of the new
	 * object instead of assuming that the RM used the requested size. */
	got = page_size_of(p.attr, p.attr2);
	if (got == 0 && DRF_VAL(OS32, _ATTR, _PAGE_SIZE, p.attr) ==
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT) {
		rc = surface_query(c, m->h, &surface, err, errlen);
		if (rc != NVRM_OK) {
			give_back(c, m);
			return (rc);
		}
		rc = alloc_page_size(c, m->h, surface.attr, &ps, err, errlen);
		if (rc != NVRM_OK) {
			give_back(c, m);
			return (rc);
		}
		if (ps.answer == PAGE_ANSWER_NO_QUERY) {
			give_back(c, m);
			snprintf(err, errlen, "the RM does not support "
			    "NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE, so the page "
			    "size of the requested %ju KiB page of the new "
			    "allocation cannot be known; the object was freed: "
			    "this RM version cannot be used for that "
			    "allocation", (uintmax_t)(a->page_size >> 10));
			return (NVRM_E_NOTSUP);
		}
		if (ps.bytes == 0) {
			give_back(c, m);
			/* The core always passes a page size (the caller's or
			 * its default), so 0 never reaches this backend. */
			snprintf(err, errlen, "the RM did not say which page "
			    "size it used for the requested %ju KiB page; the "
			    "object was freed: this RM version cannot be used "
			    "for that allocation",
			    (uintmax_t)(a->page_size >> 10));
			return (NVRM_E_NOTSUP);
		}
		got = ps.bytes;
	}
	/* A size the table does not have means the RM used a page this library
	 * cannot check mappings against, so the object is given back. */
	if (!page_size_known(got)) {
		give_back(c, m);
		snprintf(err, errlen, "the RM allocated with a page size this "
		    "library does not know");
		return (NVRM_E_NOTSUP);
	}
	m->bytes = p.size;
	m->place = a->place;
	out->bytes = p.size;
	out->page_size = got;
	out->place = a->place;
	out->coherency = NVRM_COH_CACHED;
	out->handle = (uint64_t)m->h;
	/* The page kind the object has: a request of DEFAULT is the pitch
	 * layout, which is what the RM lays an allocation out in. */
	out->pte_kind = a->pte_kind == NVRM_PTE_KIND_DEFAULT ?
	    NVRM_PTE_KIND_PITCH : a->pte_kind;
	out->compress = a->compress;
	*mp = m;
	return (NVRM_OK);
}

static int
rmm_mem_register(nvrm_bclient *c, void *addr, uint64_t bytes, nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	NV_OS_DESC_MEMORY_ALLOCATION_PARAMS p;
	nvrm_bmem *m;
	NvU32 st;

	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	memset(&p, 0, sizeof(p));
	p.type = NVOS32_TYPE_IMAGE;
	p.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _PCI) |
	    DRF_DEF(OS32, _ATTR, _FORMAT, _PITCH) |
	    DRF_DEF(OS32, _ATTR, _COHERENCY, _CACHED);
	p.descriptor = NV_PTR_TO_NvP64(addr);
	p.limit = bytes - 1;
	p.descriptorType = NVOS32_DESCRIPTOR_TYPE_VIRTUAL_ADDRESS;
	m->c = c;
	m->h = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_alloc(c->s, c->device, &m->h,
	    NV01_MEMORY_SYSTEM_OS_DESCRIPTOR, &p, sizeof(p));
	if (st != NV_OK) {
		free(m);
		return (nvrm_rmm_status_fail(err, errlen, "registering user pages",
		    st));
	}
	m->bytes = bytes;
	m->place = NVRM_PLACE_SYSMEM;
	out->bytes = bytes;
	out->page_size = 4096;
	out->place = NVRM_PLACE_SYSMEM;
	out->coherency = NVRM_COH_CACHED;
	out->handle = (uint64_t)m->h;
	/* Registered pages are the caller's own: they have no page kind
	 * and no compression policy of their own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	*mp = m;
	return (NVRM_OK);
}

/* The core has no handle left after this, so the record goes either way; a
 * refused free leaves the object with the RM client until it closes. */
static int
rmm_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	int rc;

	rc = free_object(m->c, m->h, owner, "freeing the memory object", err,
	    errlen);
	free(m);
	return (rc);
}

/*
 * The local half of a release: the backend record goes, the RM object
 * stays (the device may still be using it) and dies with the RM client.
 * No ioctl, no RM call: the core calls this after the client closed.
 */
static void
rmm_mem_forget(nvrm_bmem *m)
{
	free(m);
}

/* The same for a VA reservation. */
static void
rmm_res_forget(nvrm_bres *r)
{
	/* The client may be open still (a release refused at its close) and
	 * others are behind this record in the list: it leaves the list. */
	res_unlink(r);
	free(r);
}

/* ---- GPU mappings -------------------------------------------------------- */

static int
rmm_map_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t offset,
    uint64_t length, int read_only, char *err, size_t errlen)
{
	NVOS46_PARAMETERS p;
	nvrm_bclient *c = m->c;

	memset(&p, 0, sizeof(p));
	p.hClient = c->s->client;
	p.hDevice = c->device;
	p.hDma = r->h;
	p.hMemory = m->h;
	p.offset = offset;
	p.length = length;
	p.flags = DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE) |
	    (read_only ? DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_ONLY) :
		DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE)) |
	    (m->place == NVRM_PLACE_SYSMEM ?
		DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE) : 0);
	p.dmaOffset = va;
	if (SYS->ioctl(c->s->fd, IOC_MAP_DMA, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen, "NV_ESC_RM_MAP_MEMORY_DMA",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_MAP_MEMORY_DMA", p.status));
}

static int
rmm_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	NVOS47_PARAMETERS p;
	nvrm_bclient *c = m->c;

	if (!owner)
		return (NVRM_OK);
	memset(&p, 0, sizeof(p));
	p.hClient = c->s->client;
	p.hDevice = c->device;
	p.hDma = r->h;
	p.hMemory = m->h;
	p.dmaOffset = va;
	p.size = length;
	if (SYS->ioctl(c->s->fd, IOC_UNMAP_DMA, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen, "NV_ESC_RM_UNMAP_MEMORY_DMA",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_UNMAP_MEMORY_DMA", p.status));
}

/* ---- CPU mappings -------------------------------------------------------- */

/* The RM's name for a memory object. */
NvHandle
nvrm_rmm_handle(const nvrm_bmem *m)
{
	return (m->h);
}

/* A CPU mapping of an RM object by handle: the RM names the address, the
 * OS layer maps the descriptor.  The cookie is the RM's address for the
 * mapping.  A fixed address asks for the mapping at that address, never
 * over another mapping (MAP_EXCL: the kernel refuses an occupied range
 * and the check and the map are one step); 0 lets the kernel pick. */
int
nvrm_rmm_map_handle(nvrm_bclient *c, const struct nvrm_rm_map_req *req,
    struct nvrm_rm_map *map, char *err, size_t errlen)
{
	const NvHandle h = req->h;
	const uint64_t bytes = req->bytes, fixed = req->fixed;
	const unsigned prot = req->prot;
	const int fd = req->fd;
	nv_ioctl_nvos33_parameters_with_fd p;
	char scratch[8];
	void *a;
	int flags = MAP_SHARED;

	memset(&p, 0, sizeof(p));
	p.params.hClient = c->s->client;
	p.params.hDevice = c->device;
	p.params.hMemory = h;
	p.params.offset = 0;
	p.params.length = bytes;
	p.fd = fd;
	if (SYS->ioctl(c->s->fd, IOC_MAP_MEMORY, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen, "NV_ESC_RM_MAP_MEMORY",
		    IOCTL_FAILED));
	if (p.params.status != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen, "NV_ESC_RM_MAP_MEMORY",
		    p.params.status));
	map->cookie = p.params.pLinearAddress;
	/* The OS layer set the mapping context on this descriptor; the
	 * offset is not used (nvidia_mmap_dev_single). */
	if (fixed != 0)
		flags |= MAP_FIXED | MAP_EXCL;
	a = mmap(fixed != 0 ? (void *)(uintptr_t)fixed : NULL, bytes,
	    ((prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0), flags, fd, 0);
	if (a == MAP_FAILED) {
		int e = errno;
		int rc = NVRM_E_IO;

		if (nvrm_mmap_range_taken(fixed, e)) {
			/* The kernel refuses an occupied range
			 * (MAP_FIXED|MAP_EXCL), with ENOMEM on FreeBSD and
			 * EEXIST elsewhere: the range is taken, and the
			 * mapping that is there stays. */
			snprintf(err, errlen, "the range at 0x%jx is already "
			    "mapped or the address space is exhausted (errno %d)",
			    (uintmax_t)fixed, e);
			rc = NVRM_E_BUSY;
		} else
			snprintf(err, errlen, "mmap of the device failed: %s",
			    strerror(e));
		/* The driver made a mapping for this descriptor: it must
		 * not keep it.  The mmap error is the one to report. */
		(void)nvrm_rmm_unmap_handle(c, h, map->cookie, NULL, bytes,
		    scratch, sizeof(scratch));
		return (rc);
	}
	map->addr = a;
	return (NVRM_OK);
}

/* The RM's unmap of a CPU mapping: the address it gave, and the mapping
 * itself when the caller had one (NULL when it never came about). */
int
nvrm_rmm_unmap_handle(nvrm_bclient *c, NvHandle h, NvP64 cookie, void *addr,
    uint64_t bytes, char *err, size_t errlen)
{
	NVOS34_PARAMETERS p;

	if (addr != NULL)
		munmap(addr, bytes);
	memset(&p, 0, sizeof(p));
	p.hClient = c->s->client;
	p.hDevice = c->device;
	p.hMemory = h;
	p.pLinearAddress = cookie;
	if (SYS->ioctl(c->s->fd, IOC_UNMAP_MEMORY, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen, "NV_ESC_RM_UNMAP_MEMORY",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_UNMAP_MEMORY", p.status));
}

/* Tell the driver to forget the CPU mapping it made. */
static int
rm_forget_mapping(nvrm_bclient *c, NvHandle h, uint64_t cookie, char *err,
    size_t errlen)
{
	return (nvrm_rmm_unmap_handle(c, h, (NvP64)cookie, NULL, 0, err,
	    errlen));
}

static int
rmm_map_cpu(nvrm_bmem *m, int fd, unsigned prot, uint64_t fixed, void **addr,
    uint64_t *cookie, char *err, size_t errlen)
{
	struct nvrm_rm_map map;
	int rc;

	const struct nvrm_rm_map_req req = {
		.h = m->h, .bytes = m->bytes, .prot = prot, .fixed = fixed,
		.fd = fd,
	};

	rc = nvrm_rmm_map_handle(m->c, &req, &map, err, errlen);
	if (rc == NVRM_OK) {
		*cookie = (uint64_t)map.cookie;
		*addr = map.addr;
	}
	return (rc);
}

static int
rmm_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner, char *err,
    size_t errlen)
{
	munmap(addr, m->bytes);
	if (!owner)
		return (NVRM_OK);
	return (rm_forget_mapping(m->c, m->h, cookie, err, errlen));
}

/*
 * Replace the CPU mapping with anonymous memory, in place.  The range is
 * replaced first, so that it stays mapped and no other thread can take
 * the address in between; then the driver is told to forget the mapping
 * it made, without the range being unmapped.
 *
 * The driver may refuse to forget the mapping.  Then the original mapping
 * is put back over the anonymous memory, so that the range is what it was
 * (the documented behaviour of a refused overmap).  If that fails too, the
 * range holds memory that is not the object's any more: *replaced says so,
 * and the caller drops the record of the mapping.
 */
static int
rmm_overmap_cpu(nvrm_bmem *m, const nvrm_cmap_info *cm, void *addr,
    int *replaced, char *err, size_t errlen)
{
	nvrm_bclient *c = m->c;
	void *a;
	int rc;

	*replaced = 0;
	a = mmap(addr, cm->length, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANON,
	    -1, 0);
	if (a == MAP_FAILED) {
		snprintf(err, errlen, "the anonymous mapping failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	rc = rm_forget_mapping(c, m->h, cm->cookie, err, errlen);
	if (rc == NVRM_OK) {
		*replaced = 1;
		return (NVRM_OK);
	}
	/* The driver refused: put the original mapping back.  The same
	 * mapping as the one that was there: shared, as the mapping of the
	 * object was. */
	a = mmap(addr, cm->length,
	    ((cm->prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((cm->prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0),
	    MAP_SHARED | MAP_FIXED, cm->fd, 0);
	if (a == MAP_FAILED) {
		/* The range holds anonymous memory now: the caller must not
		 * use it as the object's memory any more. */
		*replaced = 1;
		snprintf(err, errlen, "the driver refused to forget the "
		    "mapping and the original mapping could not be put back: "
		    "%s", strerror(errno));
		return (rc);
	}
	/* The range is the object's again: the refusal is what the caller
	 * is told about, and the record stays.  The driver still holds the
	 * mapping it refused to forget, so nothing is told to it. */
	return (rc);
}

/* ---- sharing ------------------------------------------------------------- */

static int
rmm_export_fd(nvrm_bmem *m, int fd, char *err, size_t errlen)
{
	NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS p;
	nvrm_bclient *c = m->c;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
	p.object.data.rmObject.hDevice = c->device;
	p.object.data.rmObject.hParent = c->device;
	p.object.data.rmObject.hObject = m->h;
	p.fd = fd;
	st = nvrm_rm_control(c->s, c->s->client,
	    NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD, &p, sizeof(p));
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD", st));
}

static int
rmm_import_fd(nvrm_bclient *c, int fd, nvrm_bmem **mp, nvrm_bmem_info *out,
    char *err, size_t errlen)
{
	NV0000_CTRL_OS_UNIX_IMPORT_OBJECT_FROM_FD_PARAMS p;
	nvrm_bmem *m;
	char scratch[8];
	NvU32 st;
	int rc;

	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	memset(&p, 0, sizeof(p));
	p.fd = fd;
	p.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
	p.object.data.rmObject.hDevice = c->device;
	p.object.data.rmObject.hParent = c->device;
	p.object.data.rmObject.hObject = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_control(c->s, c->s->client,
	    NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD, &p, sizeof(p));
	if (st != NV_OK) {
		free(m);
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD", st));
	}
	m->c = c;
	m->h = p.object.data.rmObject.hObject;
	rc = surface_info(c, m->h, out, err, errlen);
	if (rc != NVRM_OK) {
		/* The surface-info error is the one to report. */
		(void)free_object(c, m->h, 1, "freeing the import", scratch,
		    sizeof(scratch));
		free(m);
		return (rc);
	}
	m->bytes = out->bytes;
	m->place = out->place;
	out->handle = (uint64_t)m->h;
	*mp = m;
	return (NVRM_OK);
}

static int
rmm_host_arm64(void)
{
#ifdef __aarch64__
	return (1);
#else
	return (0);
#endif
}

const nvrm_mem_ops nvrm_rm_mem_ops = {
	.client_open = rmm_client_open,
	.client_close = rmm_client_close,
	.desc_open = rmm_desc_open,
	.va_reserve = rmm_va_reserve,
	.va_release = rmm_va_release,
	.mem_alloc = rmm_mem_alloc,
	.mem_register = rmm_mem_register,
	.mem_free = rmm_mem_free,
	.mem_forget = rmm_mem_forget,
	.res_forget = rmm_res_forget,
	.map_gpu = rmm_map_gpu,
	.unmap_gpu = rmm_unmap_gpu,
	.map_cpu = rmm_map_cpu,
	.unmap_cpu = rmm_unmap_cpu,
	.overmap_cpu = rmm_overmap_cpu,
	.export_fd = rmm_export_fd,
	.import_fd = rmm_import_fd,
	.host_arm64 = rmm_host_arm64,
	.cpu_access = NULL,
};
