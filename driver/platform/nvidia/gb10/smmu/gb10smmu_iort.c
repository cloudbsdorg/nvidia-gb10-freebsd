/*
 * Copyright (c) 2026 Dave Cottlehuber
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The IORT parser of gb10smmu.
 *
 * It answers one question: which SMMU stands in front of the GPU, which
 * stream IDs of that SMMU the GPU's requester IDs become, and which memory
 * the firmware reserves for the GPU.  Everything it reads comes from the
 * table the firmware wrote; nothing is guessed and nothing is assumed.
 *
 * Every read is bounded twice: by the length of the table and by the length
 * of the node the read belongs to, and the bounds are checked before the
 * read happens.  A table that does not make sense is an error the caller
 * must act on: the parser never returns a partial answer.
 *
 * The offsets are the ones of Arm DEN 0049 and of FreeBSD's own reader,
 * sys/arm64/acpica/acpi_iort.c; gb10smmu_iort.h says which is which.
 */
#include "gb10smmu_iort_priv.h"


/*
 * iort_walk - walk the table's nodes, one at a time.
 *
 * Every node's mapping array is checked, whether the node is one the
 * callback uses.  An error from the callback stops the walk: the table is
 * not walked past what does not make sense.
 *
 * The walk covers exactly the nodes the header counts.  A table that holds
 * fewer nodes than it claims is an error, and so is one that holds more:
 * a table that is cut short says nothing about the devices it describes,
 * and a node the header does not count may be the one that matters.  The
 * parser never answers from half a table.
 */
static int
iort_walk(struct iort_parse *p, iort_walk_fn *fn)
{
	uint32_t off = p->c.first;
	int error;

	p->c.seen = 0;
	while (p->c.seen < p->c.count) {
		ACPI_IORT_NODE *node;
		ACPI_IORT_ID_MAPPING *maps;

		if (off >= p->c.len)
			return (iort_err_count(p->err,
			    GB10SMMU_IORT_EFORMAT,
			    "the table holds fewer nodes than it claims", off,
			    p->c.count, p->c.seen));
		error = iort_read_node(&p->c, off, &node, &maps, p->err);
		if (error != 0)
			return (error);
		error = fn(p, off, node, maps);
		if (error != 0)
			return (error);
		off += node->Length;
	}
	if (off < p->c.len && !iort_all_zero(p->c.base + off, p->c.len - off))
		return (iort_err_count(p->err, GB10SMMU_IORT_EFORMAT,
		    "the table holds more nodes than it claims", off, p->c.count,
		    p->c.seen));
	return (0);
}

static int iort_pass1_mappings(struct iort_parse *p, uint32_t off,
    ACPI_IORT_NODE *node, ACPI_IORT_ID_MAPPING *maps);

/*
 * iort_pass1_node - what one node says about the GPU.
 *
 * Only a PCI root complex on the GPU's PCI segment holds the GPU's
 * mappings.  The question the parser is asked is a PCI requester ID, and
 * the root complex is the node whose ID space is the PCI requester-ID
 * space.
 *
 * A named component is not one: its ID space is a device ID space, a
 * different one, and resolving a PCI requester ID through it would give
 * the GPU the stream IDs of another device.  FreeBSD's own reader keeps
 * the two spaces apart: iort_pci_rc_map() walks the root complexes and
 * serves acpi_iort_map_pci_smmuv3(seg, rid, ...), while
 * iort_named_comp_map() walks the named components and is keyed by the
 * component's device name.
 */
static int
iort_pass1_node(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	const ACPI_IORT_ROOT_COMPLEX *rc;
	int error;

	if (node->Type != ACPI_IORT_NODE_PCI_ROOT_COMPLEX)
		return (0);
	error = iort_read_root_complex(node, off, &rc, p->err);
	if (error != 0)
		return (error);
	if (rc->PciSegmentNumber != p->query->seg)
		return (0);	/* another segment's GPU */
	return (iort_pass1_mappings(p, off, node, maps));
}

/*
 * iort_pass1_mappings - the mappings of a holder that cover the GPU.
 *
 * The first mapping that covers the GPU's requester ID says which SMMU the
 * GPU is behind.  A second mapping that says something else is a table
 * that contradicts itself, and the parser says so instead of choosing.
 */
static int
iort_pass1_mappings(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	uint32_t i;

	for (i = 0; maps != NULL && i < node->MappingCount; i++) {
		struct iort_mapinfo info;
		struct iort_range in, out;
		uint32_t smmu_off;
		int error;

		error = iort_map_info(&maps[i], off, p->query, &info, p->err);
		if (error != 0)
			return (error);
		if (!info.covers)
			continue;
		in.lo = in.hi = info.next;
		error = iort_resolve_range(&p->c, maps[i].OutputReference, in,
		    &out, &smmu_off, 0, p->err);
		if (error == GB10SMMU_IORT_ENODE)
			continue;	/* it leads elsewhere */
		if (error != 0)
			return (error);
		if (!p->have_smmu) {
			p->have_smmu = 1;
			p->gpu_smmu = smmu_off;
			p->out->gpu_sid = (uint32_t)out.lo;
			p->out->holder_node = off;
			p->out->holder_type = node->Type;
		} else if (p->gpu_smmu != smmu_off) {
			return (iort_err(p->err, GB10SMMU_IORT_EAMBIG,
			    "the requester ID leads to two SMMUs", off,
			    node->Length, node->Type, smmu_off));
		} else if (p->out->gpu_sid != out.lo) {
			return (iort_err(p->err, GB10SMMU_IORT_EAMBIG,
			    "the requester ID leads to two stream IDs", off,
			    node->Length, node->Type, out.lo));
		}
		error = iort_add_holder(p, off, node);
		if (error != 0)
			return (error);
	}
	return (0);
}

/*
 * iort_pass1 - the node that covers the GPU, and the SMMU it leads to.
 */
static int
iort_pass1(struct iort_parse *p)
{
	int error;

	error = iort_walk(p, iort_pass1_node);
	if (error != 0)
		return (error);
	if (!p->have_smmu)
		return (iort_err(p->err, GB10SMMU_IORT_ENODE,
		    "no mapping covers the GPU's requester ID", p->query->rid, 0,
		    0, p->query->rid));
	return (0);
}

/*
 * iort_read_smmu - the SMMU the GPU's requester ID leads to.
 */
static int
iort_read_smmu(struct iort_parse *p)
{
	ACPI_IORT_NODE *smmu_node;
	const ACPI_IORT_SMMU_V3 *smmu;
	int error;

	error = iort_node_at(&p->c, p->gpu_smmu, &smmu_node, p->err);
	if (error != 0)
		return (error);
	error = iort_read_smmuv3(smmu_node, p->gpu_smmu, &smmu, p->err);
	if (error != 0)
		return (error);
	memcpy(&p->out->smmu_base, &smmu->BaseAddress,
	    sizeof(p->out->smmu_base));
	p->out->smmu_model = smmu->Model;
	p->out->smmu_flags = smmu->Flags;
	p->out->smmu_node = p->gpu_smmu;
	return (0);
}

/*
 * iort_pass2_mappings - the stream-ID ranges of the GPU's mappings.
 *
 * Keep the root complex ranges for diagnostics.  DEN 0049 E.g A.1
 * illustrates why a range can include many other PCI functions.  Only
 * the requester resolved in pass 1 selects the GPU's STE.
 *
 * The stream IDs are the ones the chain resolves to: the IDs of the
 * SMMUv3 the GPU is behind, not the IDs of a node in between.  A chain
 * that goes from a root complex to an SMMU (v2) and on to the SMMUv3
 * gives the stream IDs of the SMMUv3.
 */
static int
iort_pass2_mappings(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	uint32_t i;

	for (i = 0; maps != NULL && i < node->MappingCount; i++) {
		struct iort_mapinfo info;
		struct iort_range out;
		uint32_t smmu_off;
		int error;

		error = iort_map_info(&maps[i], off, p->query, &info, p->err);
		if (error != 0)
			return (error);
		error = iort_resolve_range(&p->c, maps[i].OutputReference,
		    info.sid, &out, &smmu_off, 0, p->err);
		if (error == GB10SMMU_IORT_ENODE)
			continue;
		if (error != 0)
			return (error);
		if (smmu_off != p->gpu_smmu)
			continue;

		if (!p->have_rid) {
			p->rid_lo = info.rid.lo;
			p->rid_hi = info.rid.hi;
			p->have_rid = 1;
		} else {
			if (info.rid.lo < p->rid_lo)
				p->rid_lo = info.rid.lo;
			if (info.rid.hi > p->rid_hi)
				p->rid_hi = info.rid.hi;
		}
		if (p->out->nsid == GB10SMMU_MAX_SIDRANGE)
			return (iort_err(p->err, GB10SMMU_IORT_ETOOBIG,
			    "too many stream-ID ranges for the GPU", off,
			    node->Length, node->Type, p->out->nsid));
		p->out->sid[p->out->nsid].lo = (uint32_t)out.lo;
		p->out->sid[p->out->nsid].hi = (uint32_t)out.hi;
		p->out->nsid++;
	}
	return (0);
}

/*
 * iort_pass2_node - one node's mappings, if the node holds the GPU's.
 */
static int
iort_pass2_node(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	if (!iort_holder(p->holders, p->nholders, off))
		return (0);
	return (iort_pass2_mappings(p, off, node, maps));
}

/*
 * iort_pass2 - every mapping that leads to the GPU's SMMU.
 */
static int
iort_pass2(struct iort_parse *p)
{
	int error;

	error = iort_walk(p, iort_pass2_node);
	if (error != 0)
		return (error);
	if (p->out->nsid == 0)
		return (iort_err(p->err, GB10SMMU_IORT_ENODE,
		    "the GPU has no mapping to its SMMU", p->out->holder_node, 0,
		    p->out->holder_type, 0));
	p->out->rid_lo = (uint32_t)p->rid_lo;
	p->out->rid_hi = (uint32_t)p->rid_hi;
	return (0);
}

/*
 * iort_pass3_rmr - the RMR node's regions, if they are the GPU's.
 *
 * An RMR node names the node the reservation is for in its ID mapping: the
 * output reference is the root complex the reserved memory belongs to.
 */
static int
iort_pass3_rmr(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	const ACPI_IORT_RMR *rmr;
	const ACPI_IORT_RMR_DESC *desc;
	uint32_t i;
	int error;

	error = iort_read_rmr(node, off, &rmr, p->err);
	if (error != 0)
		return (error);
	if (maps == NULL)
		return (0);
	for (i = 0; i < node->MappingCount; i++) {
		if (iort_holder(p->holders, p->nholders,
		    maps[i].OutputReference))
			break;
	}
	if (i == node->MappingCount)
		return (0);	/* the memory is not the GPU's */
	error = iort_read_rmr_descs(node, off, rmr, &desc, p->err);
	if (error != 0)
		return (error);
	for (i = 0; i < rmr->RmrCount; i++) {
		uint64_t base, len;

		if (desc[i].Length == 0)
			continue;
		memcpy(&base, &desc[i].BaseAddress, sizeof(base));
		memcpy(&len, &desc[i].Length, sizeof(len));
		p->out->nrmr_total++;
		if (p->out->nrmr < p->out->nrmr_max) {
			p->out->rmr[p->out->nrmr].base = base;
			p->out->rmr[p->out->nrmr].length = len;
			p->out->nrmr++;
		}
	}
	return (0);
}

/*
 * iort_pass3_node - one RMR node's regions, if the node is the GPU's.
 */
static int
iort_pass3_node(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node,
    ACPI_IORT_ID_MAPPING *maps)
{
	if (node->Type != ACPI_IORT_NODE_RMR)
		return (0);
	return (iort_pass3_rmr(p, off, node, maps));
}

/*
 * iort_pass3 - the memory the firmware reserves for the GPU.
 */
static int
iort_pass3(struct iort_parse *p)
{
	int error;

	error = iort_walk(p, iort_pass3_node);
	if (error != 0)
		return (error);
	/*
	 * More RMR regions than the caller can hold is not something to
	 * swallow: the caller is told how many there are and parses again
	 * with room for them.  Nothing is mapped from a truncated list.
	 */
	if (p->out->nrmr_total > p->out->nrmr_max)
		return (iort_err(p->err, GB10SMMU_IORT_ETOOBIG,
		    "more RMR regions than the caller can hold", 0, 0, 0,
		    (uint64_t)p->out->nrmr_total));
	return (0);
}

/*
 * gb10smmu_iort_parse - read the GPU's facts out of an ACPI IORT table.
 *
 * The table is walked three times:
 *
 *   1. the node that covers the GPU's segment and requester ID, and the
 *      SMMUv3 node its mappings lead to;
 *   2. every mapping of that node (and of every other root complex on the
 *      GPU's segment) that leads to that SMMU: the GPU's stream IDs,
 *      all of them, not the first one found;
 *   3. the RMR nodes that reserve memory for the GPU's node.
 *
 * The table is small (about a kilobyte), so three passes are cheaper than
 * building a list of nodes.
 */
int
gb10smmu_iort_parse(const void *table, size_t tablelen,
    const struct gb10smmu_iort_query *query, struct gb10smmu_iort *out,
    struct gb10smmu_iort_error *err)
{
	const ACPI_TABLE_HEADER *hdr = table;
	const ACPI_TABLE_IORT *iort = table;
	struct gb10smmu_rmr *rmr_store = out->rmr;
	int rmr_max = out->nrmr_max;
	struct iort_parse p;
	int error;

	memset(out, 0, sizeof(*out));
	out->rmr = rmr_store;
	out->nrmr_max = rmr_max;

	if (tablelen < sizeof(ACPI_TABLE_HEADER) ||
	    hdr->Length < sizeof(ACPI_TABLE_IORT) ||
	    hdr->Length > tablelen)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the table is not a usable IORT", 0, hdr->Length, 0,
		    (uint64_t)tablelen));
	if (memcmp(hdr->Signature, ACPI_SIG_IORT,
	    sizeof(hdr->Signature)) != 0)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the table is not an IORT", 0, hdr->Length, 0, 0));
	if (iort->NodeCount == 0)
		return (iort_err(err, GB10SMMU_IORT_ENODE,
		    "the IORT has no nodes", 0, hdr->Length, 0, 0));
	if (iort->NodeOffset < sizeof(ACPI_TABLE_IORT) ||
	    iort->NodeOffset > hdr->Length)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the first node is outside the table", iort->NodeOffset,
		    hdr->Length, 0, iort->NodeOffset));

	memset(&p, 0, sizeof(p));
	p.query = query;
	p.out = out;
	p.err = err;
	p.c.base = (char *)(uintptr_t)table;
	p.c.len = hdr->Length;
	p.c.first = iort->NodeOffset;
	p.c.count = iort->NodeCount;

	/*
	 * Pass 1: the node that covers the GPU's segment and requester ID,
	 * and the SMMUv3 node its mappings lead to.
	 */
	error = iort_pass1(&p);
	if (error != 0)
		return (error);
	error = iort_read_smmu(&p);
	if (error != 0)
		return (error);

	/*
	 * Pass 2: every mapping that leads to the GPU's SMMU, from the nodes
	 * that hold them.  The GPU may have more than one: its requester IDs
	 * can be split over several mappings, and all of them are the GPU's.
	 */
	error = iort_pass2(&p);
	if (error != 0)
		return (error);

	/*
	 * Pass 3: the memory the firmware reserves for the GPU.  An RMR node
	 * names the node the reservation is for in its ID mapping: the output
	 * reference is the root complex (or named component) the reserved
	 * memory belongs to.
	 */
	error = iort_pass3(&p);
	if (error != 0)
		return (error);
	return (0);
}
