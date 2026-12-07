/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_surface.c - page sizes, attributes and surface queries of the RM
 *   memory backend.
 */
#include <sys/param.h>

#include <ctrl/ctrl0000/ctrl0000client.h>
#include <ctrl/ctrl0041.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* ---- memory -------------------------------------------------------------- */

/*
 * Page sizes and the RM's attribute fields: one table, used both ways.  The
 * big page is 64 KiB on every GPU generation that has huge pages (nvos.h,
 * NVOS32_ATTR_PAGE_SIZE), which the chip family table's page sizes imply; the
 * huge page is chosen by ATTR2.
 */
static const struct page_attr {
	uint64_t	bytes;
	NvU32		size, huge;	/* NVOS32_ATTR_PAGE_SIZE_*,
	    ATTR2 _HUGE_* */
} page_attrs[] = {
	{ 4096, NVOS32_ATTR_PAGE_SIZE_4KB, 0 },
	{ 65536, NVOS32_ATTR_PAGE_SIZE_BIG, 0 },
	{ 2097152, NVOS32_ATTR_PAGE_SIZE_HUGE,
	    NVOS32_ATTR2_PAGE_SIZE_HUGE_2MB },
	{ 536870912, NVOS32_ATTR_PAGE_SIZE_HUGE,
	    NVOS32_ATTR2_PAGE_SIZE_HUGE_512MB },
};

int
nvrm_rmm_page_size_attrs(uint64_t ps, NvU32 *attr, NvU32 *attr2)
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
uint64_t
nvrm_rmm_page_size_of(NvU32 attr, NvU32 attr2)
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
int
nvrm_rmm_page_size_known(uint64_t ps)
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
NvU32
nvrm_rmm_pte_kind_attr(uint32_t kind)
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
NvU32
nvrm_rmm_compress_attr(uint32_t compress)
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

/* Query without interpreting DEFAULT, so allocation can tell it from an RM
 * control failure without looking at an error message. */
int
nvrm_rmm_surface_query(nvrm_bclient *c, NvHandle h, surface_raw *out, char *err,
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
int
nvrm_rmm_alloc_page_size(nvrm_bclient *c, NvHandle h, NvU32 attr,
    struct page_size *ps,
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
	if (!nvrm_rmm_page_size_known(ps->bytes)) {
		snprintf(err, errlen, "the RM reported an unsupported page "
		    "size of %ju bytes for %s: this library does not support "
		    "that page size", (uintmax_t)ps->bytes, what);
		return (NVRM_E_NOTSUP);
	}
	return (NVRM_OK);
}

/* Size, page size, place and CPU coherency of an imported object. */
int
nvrm_rmm_surface_info(nvrm_bclient *c, NvHandle h, nvrm_bmem_info *out,
    char *err,
    size_t errlen)
{
	surface_raw raw;
	struct page_size ps;
	int rc;

	rc = nvrm_rmm_surface_query(c, h, &raw, err, errlen);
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
	 * values are described by NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE".
	 * */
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
