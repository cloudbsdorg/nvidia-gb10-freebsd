/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_obj.c - memory objects and GPU mappings of the RM memory
 *   backend.
 */
#include <sys/ioctl.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <class/cl003e.h>
#include <class/cl0040.h>
#include <class/cl0071.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* Hand a just-allocated object back to the RM and drop its record. */
static void
give_back(nvrm_bclient *c, nvrm_bmem *m)
{
	(void)nvrm_rm_free(c->s, c->device, m->h);
	free(m);
}

int
nvrm_rmm_mem_alloc(nvrm_bclient *c, const nvrm_balloc *a, nvrm_bmem **mp,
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
	nvrm_rmm_fill_alloc(&p, a->bytes);
	p.attr = nvrm_rmm_pte_kind_attr(a->pte_kind) |
	    nvrm_rmm_compress_attr(a->compress) |
	    (vid ? DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
		DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE) :
		DRF_DEF(OS32, _ATTR, _LOCATION, _PCI) |
		DRF_DEF(OS32, _ATTR, _COHERENCY, _CACHED));
	if (nvrm_rmm_page_size_attrs(a->page_size, &p.attr,
	    &p.attr2) != NVRM_OK) {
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
	got = nvrm_rmm_page_size_of(p.attr, p.attr2);
	if (got == 0 && DRF_VAL(OS32, _ATTR, _PAGE_SIZE, p.attr) ==
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT) {
		rc = nvrm_rmm_surface_query(c, m->h, &surface, err, errlen);
		if (rc != NVRM_OK) {
			give_back(c, m);
			return (rc);
		}
		rc = nvrm_rmm_alloc_page_size(c, m->h, surface.attr, &ps, err,
		    errlen);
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
	if (!nvrm_rmm_page_size_known(got)) {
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

int
nvrm_rmm_mem_register(nvrm_bclient *c, void *addr, uint64_t bytes,
    nvrm_bmem **mp,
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
		return (nvrm_rmm_status_fail(err, errlen,
		    "registering user pages",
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
int
nvrm_rmm_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	int rc;

	rc = nvrm_rmm_free_object(m->c, m->h, owner,
	    "freeing the memory object", err,
	    errlen);
	free(m);
	return (rc);
}

/*
 * The local half of a release: the backend record goes, the RM object
 * stays (the device may still be using it) and dies with the RM client.
 * No ioctl, no RM call: the core calls this after the client closed.
 */
void
nvrm_rmm_mem_forget(nvrm_bmem *m)
{
	free(m);
}

/* ---- GPU mappings -------------------------------------------------------- */

int
nvrm_rmm_map_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t offset,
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
	if (nvrm_rmm_sys()->ioctl(c->s->fd, IOC_MAP_DMA, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV_ESC_RM_MAP_MEMORY_DMA",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_MAP_MEMORY_DMA", p.status));
}

int
nvrm_rmm_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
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
	if (nvrm_rmm_sys()->ioctl(c->s->fd, IOC_UNMAP_DMA, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV_ESC_RM_UNMAP_MEMORY_DMA",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_UNMAP_MEMORY_DMA", p.status));
}
