/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_check.c - the checks of a kernel description and the QMD it is
 *   built into.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_compute_priv.h"

/* ---- messages ------------------------------------------------------------ */

/* Say why in err (when there is one) and return rc. */
static int
refuse(char *err, size_t errlen, int rc, const char *fmt, ...)
{
	va_list ap;

	if (err != NULL && errlen != 0) {
		va_start(ap, fmt);
		vsnprintf(err, errlen, fmt, ap);
		va_end(ap);
	}
	return (rc);
}

/* ---- the kernel ---------------------------------------------------------- */

/* Public bounds of the large-window layout. */
_Static_assert(NVRM_WINDOW_BEGIN == NVRM_LOCAL_WINDOW_BASE,
    "the refused range must begin at the local memory window");
_Static_assert(NVRM_WINDOW_END == NVRM_SHARED_WINDOW_BASE + (1ULL << 32),
    "the refused range must end where the shared memory window ends");

/* Is any byte of [va, va + bytes) inside the compute windows? */
int
nvrm_compute_in_windows(const nvrm_cs_class *row, uint64_t va, uint64_t bytes)
{
	return (va < window_end(row) && va + bytes > window_begin(row));
}

/* The checks of the description, in pieces; each says which field and why.
 * A piece returns NVRM_OK or the code of its refusal. */

/* A size member: 0 or the structure's size. */
int
nvrm_compute_size_ok(uint32_t size, size_t want)
{
	return (size == 0 || size == want);
}

static int
check_head(const nvrm_cs_class *row, const nvrm_compute_desc *k,
    char *err, size_t errlen)
{
	if (k == NULL)
		return (refuse(err, errlen, NVRM_E_INVAL, "the launch "
		    "description is NULL"));
	if (!nvrm_compute_size_ok(k->size, sizeof(*k)))
		return (refuse(err, errlen, NVRM_E_INVAL,
		    "nvrm_compute_desc.size must be 0 or "
		    "sizeof(nvrm_compute_desc)"));
	if (k->flags != 0)
		return (refuse(err, errlen, NVRM_E_INVAL,
		    "nvrm_compute_desc.flags must be 0, it is 0x%x", k->flags));
	if (k->code_va == 0 || (k->code_va % NVRM_COMPUTE_CODE_ALIGN) != 0 ||
	    (k->code_va >> VA_BITS) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "code_va 0x%jx is "
		    "not a nonzero multiple of %u below 2^%u",
		    (uintmax_t)k->code_va, NVRM_COMPUTE_CODE_ALIGN, VA_BITS));
	if (nvrm_compute_in_windows(row, k->code_va, NVRM_COMPUTE_CODE_ALIGN))
		return (refuse(err, errlen, NVRM_E_RANGE, "code_va 0x%jx is "
		    "inside the local and shared memory windows (0x%jx to "
		    "0x%jx): place the code elsewhere", (uintmax_t)k->code_va,
		    (uintmax_t)window_begin(row), (uintmax_t)window_end(row)));
	return (NVRM_OK);
}

static int
check_resources(uint32_t cls, const nvrm_compute_desc *k, char *err, size_t errlen)
{
	const nvrm_family *family = nvrm_cs_family(cls);
	unsigned limit;

	if (family == NULL)
		return (refuse(err, errlen, NVRM_E_NOTSUP,
		    "no family for compute class %#x", cls));
	limit = MIN(NVRM_COMPUTE_MAX_SMEM, family->max_smem_per_wg);

	if (k->num_gprs < 1 || k->num_gprs > MAX_GPRS)
		return (refuse(err, errlen, NVRM_E_RANGE, "num_gprs %u is not "
		    "in 1..%u", k->num_gprs, MAX_GPRS));
	if (k->barriers > MAX_BARRIERS)
		return (refuse(err, errlen, NVRM_E_RANGE, "barriers %u is "
		    "above %u", k->barriers, MAX_BARRIERS));
	if (k->max_warps_per_mp > MAX_WARPS_LIMIT ||
	    k->max_blocks_per_mp > MAX_BLOCKS_LIMIT)
		return (refuse(err, errlen, NVRM_E_RANGE, "max_warps_per_mp %u "
		    "and max_blocks_per_mp %u are above %u and %u",
		    k->max_warps_per_mp, k->max_blocks_per_mp, MAX_WARPS_LIMIT,
		    MAX_BLOCKS_LIMIT));
	if (k->smem_bytes > limit)
		return (refuse(err, errlen, NVRM_E_RANGE, "smem_bytes %u is "
		    "above %u", k->smem_bytes, limit));
	if (k->lmem_bytes != 0)
		return (refuse(err, errlen, NVRM_E_NOTSUP, "lmem_bytes %u: the "
		    "library does not set up the local memory area yet",
		    k->lmem_bytes));
	return (NVRM_OK);
}

static int
check_block(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	uint64_t threads;

	if (k->block[0] == 0 || k->block[1] == 0 || k->block[2] == 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u has "
		    "a zero dimension", k->block[0], k->block[1], k->block[2]));
	if (k->block[0] > MAX_BLOCK_XY || k->block[1] > MAX_BLOCK_XY ||
	    k->block[2] > MAX_BLOCK_Z)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u is "
		    "above %ux%ux%u", k->block[0], k->block[1], k->block[2],
		    MAX_BLOCK_XY, MAX_BLOCK_XY, MAX_BLOCK_Z));
	threads = (uint64_t)k->block[0] * k->block[1] * k->block[2];
	if (threads > NVRM_COMPUTE_MAX_THREADS)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u has "
		    "%ju threads, the most is %u", k->block[0], k->block[1],
		    k->block[2], (uintmax_t)threads, NVRM_COMPUTE_MAX_THREADS));
	return (NVRM_OK);
}

static int
check_grid(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	if (k->grid[0] == 0 || k->grid[1] == 0 || k->grid[2] == 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "grid %ux%ux%u has a "
		    "zero dimension", k->grid[0], k->grid[1], k->grid[2]));
	if (k->grid[1] > MAX_GRID_YZ || k->grid[2] > MAX_GRID_YZ)
		return (refuse(err, errlen, NVRM_E_RANGE,
		    "grid %ux%ux%u: y and "
		    "z are at most %u", k->grid[0], k->grid[1], k->grid[2],
		    MAX_GRID_YZ));
	return (NVRM_OK);
}

/* One constant buffer: its index (not seen before), size and address. */
static int
check_cbuf(const nvrm_cs_class *row, const nvrm_compute_cbuf *c, unsigned i,
    unsigned *seen, char *err, size_t errlen)
{
	if (c->index >= NVRM_COMPUTE_MAX_CBUFS)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] index %u "
		    "is not below %u", i, c->index, NVRM_COMPUTE_MAX_CBUFS));
	if ((*seen & (1U << c->index)) != 0)
		return (refuse(err, errlen, NVRM_E_INVAL, "cbufs[%u] index %u "
		    "is named twice", i, c->index));
	*seen |= 1U << c->index;
	if (c->size < NVRM_COMPUTE_CBUF_UNIT ||
	    c->size > NVRM_COMPUTE_CBUF_MAX ||
	    (c->size % NVRM_COMPUTE_CBUF_UNIT) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] size %u "
		    "is not a multiple of %u in %u..%u", i, c->size,
		    NVRM_COMPUTE_CBUF_UNIT, NVRM_COMPUTE_CBUF_UNIT,
		    NVRM_COMPUTE_CBUF_MAX));
	if (c->va == 0 || (c->va % NVRM_COMPUTE_CBUF_ALIGN) != 0 ||
	    (c->va >> VA_BITS) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] va 0x%jx "
		    "is not a nonzero multiple of %u below 2^%u", i,
		    (uintmax_t)c->va, NVRM_COMPUTE_CBUF_ALIGN, VA_BITS));
	if (nvrm_compute_in_windows(row, c->va, c->size))
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] va 0x%jx "
		    "is inside the local and shared memory windows (0x%jx to "
		    "0x%jx): place the buffer elsewhere", i, (uintmax_t)c->va,
		    (uintmax_t)window_begin(row), (uintmax_t)window_end(row)));
	return (NVRM_OK);
}

/* Validate the description: every refusal names the field. */
int
nvrm_compute_check_desc(uint32_t cls, const nvrm_compute_desc *k, char *err,
    size_t errlen)
{
	const nvrm_cs_class *row = nvrm_cs_class_find(cls);
	unsigned i, seen = 0;
	int rc;

	rc = check_head(row, k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_resources(cls, k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_block(k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_grid(k, err, errlen);
	if (rc == NVRM_OK && k->ncbufs > NVRM_COMPUTE_MAX_CBUFS)
		rc = refuse(err, errlen, NVRM_E_RANGE, "ncbufs %u is above %u",
		    k->ncbufs, NVRM_COMPUTE_MAX_CBUFS);
	/* Time: O(ncbufs).  Space: O(1). */
	for (i = 0; rc == NVRM_OK && i < k->ncbufs; i++)
		rc = check_cbuf(row, &k->cbufs[i], i, &seen, err, errlen);
	return (rc);
}

int
nvrm_compute_qmd_build(uint32_t cls_compute, const nvrm_compute_desc *k,
    void *qmd, size_t qmd_size, char *err, size_t errlen)
{
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS];
	const nvrm_cs_class *row;
	int rc;

	if (err != NULL && errlen != 0)
		err[0] = '\0';
	if (qmd == NULL)
		return (refuse(err, errlen, NVRM_E_INVAL, "the QMD buffer is "
		    "NULL"));
	row = nvrm_cs_class_find(cls_compute);
	if (row == NULL) {
		char known[64];

		nvrm_cs_class_list(known, sizeof(known));
		return (refuse(err, errlen, NVRM_E_NOTSUP, "the QMD layout of "
		    "compute class 0x%04x is not implemented: the library "
		    "knows the classes %s", cls_compute, known));
	}
	if (qmd_size < row->qmd_bytes)
		return (refuse(err, errlen, NVRM_E_INVAL, "the QMD buffer "
		    "holds %zu bytes, the QMD needs %u", qmd_size,
		    row->qmd_bytes));
	rc = nvrm_compute_check_desc(cls_compute, k, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	memset(q, 0, sizeof(q));
	nvrm_cs_build(row, cls_compute, k, q);
	memcpy(qmd, q, row->qmd_bytes);
	return (NVRM_OK);
}
