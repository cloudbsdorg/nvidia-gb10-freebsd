/*
 * Copyright (c) 2026 Dave Cottlehuber
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_iort_ranges.c - the bounds checks, the nodes and the ID ranges of the IORT parser
 */
#include "gb10smmu_iort_priv.h"


/*
 * iort_err - record what went wrong, where, and say so.
 */
int
iort_err(struct gb10smmu_iort_error *err, int code, const char *what,
    uint32_t node, uint32_t node_len, uint32_t node_type, uint64_t value)
{
	if (err != NULL) {
		err->what = what;
		err->node = node;
		err->node_len = node_len;
		err->node_type = node_type;
		err->value = value;
	}
	return (code);
}

/*
 * iort_err_count - record what went wrong where the counts do not add up.
 *
 * The node offset says where the walk stopped and the two counts say what
 * the table claimed and what it held.
 */
int
iort_err_count(struct gb10smmu_iort_error *err, int code, const char *what,
    uint32_t off, uint32_t expected, uint32_t seen)
{
	if (err != NULL) {
		err->what = what;
		err->node = off;
		err->node_len = 0;
		err->node_type = 0;
		err->value = expected;
		err->seen = seen;
	}
	return (code);
}

/*
 * iort_node_at - the node at an offset, if it is a node.
 *
 * The node must start inside the table and must end inside it, and it must
 * be at least as long as its own header.
 */
int
iort_node_at(const struct iort_ctx *c, uint32_t off, ACPI_IORT_NODE **nodep,
    struct gb10smmu_iort_error *err)
{
	ACPI_IORT_NODE *n;

	if (off > c->len || c->len - off < sizeof(ACPI_IORT_NODE))
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the node starts outside the table", off, 0, 0,
		    (uint64_t)c->len));
	n = (ACPI_IORT_NODE *)(c->base + off);
	if (n->Length < sizeof(ACPI_IORT_NODE))
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the node is shorter than its header", off, n->Length,
		    n->Type, n->Length));
	if (c->len - off < n->Length)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the node ends outside the table", off, n->Length,
		    n->Type, n->Length));
	*nodep = n;
	return (0);
}

/*
 * iort_maps_at - the ID mapping array of a node, if it is inside the node.
 *
 * The array sits at MappingOffset from the start of the node and must fit
 * in the node: the count times the size of an entry, added to the offset,
 * must not pass the end of the node.
 */
int
iort_maps_at(ACPI_IORT_NODE *node, uint32_t off,
    ACPI_IORT_ID_MAPPING **mapsp, struct gb10smmu_iort_error *err)
{
	uint64_t need;

	*mapsp = NULL;
	if (node->MappingCount == 0)
		return (0);
	if (node->MappingOffset < sizeof(ACPI_IORT_NODE))
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the mapping array overlaps the node header", off,
		    node->Length, node->Type, node->MappingOffset));
	need = (uint64_t)node->MappingCount * sizeof(ACPI_IORT_ID_MAPPING);
	if ((uint64_t)node->MappingOffset + need > (uint64_t)node->Length)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the mapping array does not fit in the node", off,
		    node->Length, node->Type, need));
	*mapsp = (ACPI_IORT_ID_MAPPING *)((char *)node + node->MappingOffset);
	return (0);
}

/*
 * iort_nodedata - the node-specific data of a node, if it fits in the node.
 *
 * NodeData is the flexible array member at the end of the common node
 * header, so it sits at node + sizeof(ACPI_IORT_NODE).  The structure to
 * read must be inside the node's own length.
 */
int
iort_nodedata(ACPI_IORT_NODE *node, uint32_t off, size_t size,
    const void **datap, struct gb10smmu_iort_error *err)
{
	if ((size_t)node->Length < sizeof(ACPI_IORT_NODE) + size)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the node data does not fit in the node", off,
		    node->Length, node->Type, (uint64_t)size));
	*datap = node->NodeData;
	return (0);
}


/*
 * iort_id_range - the IDs a mapping covers.
 *
 * IdCount is the number of IDs in the range minus one (Arm DEN 0049D, and
 * FreeBSD's own reader in sys/arm64/acpica/acpi_iort.c, which compares an
 * ID with the mapping when "entry->base <= id && id <= entry->end" with
 * entry->end = InputBase + IdCount).  The inclusive last ID of the range
 * is therefore InputBase + IdCount, and a count of zero is a range of one
 * ID.
 *
 * A count that carries the range past the end of the ID space describes
 * nothing: such a mapping is refused, and so is the table that holds it.
 */
static int
iort_id_range(const ACPI_IORT_ID_MAPPING *map, uint32_t off,
    struct iort_range *range, struct gb10smmu_iort_error *err)
{
	uint64_t base = map->InputBase;
	uint64_t count = map->IdCount;

	if (base + count > IORT_ID_MAX)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the ID mapping's range leaves the ID space", off, 0, 0,
		    count));
	range->lo = base;
	range->hi = base + count;
	return (0);
}

/*
 * iort_resolve_range - the SMMUv3 node a range of IDs leads to, and the
 * range of stream IDs it leads to.
 *
 * A mapping of a root complex names the SMMU it feeds.  When it names an
 * SMMU (v2) node, that node's own mapping carries the stream ID on, the
 * way FreeBSD's iort_smmu_trymap() follows it.
 *
 * The IDs that come out are the ones the whole chain resolves to: the
 * stream IDs of the SMMUv3, never the IDs of a node in between.  A range
 * that is split over two mappings has no single answer and is refused.
 */
int
iort_resolve_range(const struct iort_ctx *c, uint32_t ref,
    struct iort_range in, struct iort_range *out, uint32_t *smmu_off,
    int depth, struct gb10smmu_iort_error *err)
{
	ACPI_IORT_NODE *node;
	ACPI_IORT_ID_MAPPING *maps;
	uint32_t i;
	int error;

	if (depth > 2)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the mapping chain is too deep", ref, 0, 0, ref));
	error = iort_node_at(c, ref, &node, err);
	if (error != 0)
		return (error);
	if (node->Type == ACPI_IORT_NODE_SMMU_V3) {
		*smmu_off = ref;
		*out = in;
		return (0);
	}
	if (node->Type != ACPI_IORT_NODE_SMMU)
		return (GB10SMMU_IORT_ENODE);	/* not an SMMU at all */
	error = iort_maps_at(node, ref, &maps, err);
	if (error != 0)
		return (error);
	for (i = 0; maps != NULL && i < node->MappingCount; i++) {
		struct iort_range here, next;
		int error;

		error = iort_id_range(&maps[i], ref, &here, err);
		if (error != 0)
			return (error);
		if (in.lo < here.lo || in.lo > here.hi)
			continue;
		if (in.hi > here.hi)
			return (iort_err(err, GB10SMMU_IORT_EFORMAT,
			    "the ID range is split over two mappings", ref,
			    node->Length, node->Type, in.hi));
		if (maps[i].Flags & ACPI_IORT_ID_SINGLE_MAPPING) {
			next.lo = next.hi = maps[i].OutputBase;
		} else {
			if ((uint64_t)maps[i].OutputBase + (here.hi - here.lo) >
			    IORT_ID_MAX)
				return (iort_err(err, GB10SMMU_IORT_EFORMAT,
				    "the ID mapping's stream IDs leave the ID "
				    "space", ref, node->Length, node->Type,
				    maps[i].IdCount));
			next.lo = (uint64_t)maps[i].OutputBase +
			    (in.lo - maps[i].InputBase);
			next.hi = (uint64_t)maps[i].OutputBase +
			    (in.hi - maps[i].InputBase);
		}
		return (iort_resolve_range(c, maps[i].OutputReference, next,
		    out, smmu_off, depth + 1, err));
	}
	return (GB10SMMU_IORT_ENODE);
}

/*
 * iort_holder - is this node one of the nodes that hold the GPU's mappings?
 */
int
iort_holder(const uint32_t *holders, int nholders, uint32_t off)
{
	int i;

	for (i = 0; i < nholders; i++) {
		if (holders[i] == off)
			return (1);
	}
	return (0);
}

/*
 * iort_map_range - the requester IDs and the stream IDs of a mapping.
 *
 * The range of the requester IDs comes from the one helper, so the places
 * that read a mapping cannot disagree about it.  The stream IDs are the
 * same range on the other side of the mapping: the same number of IDs,
 * one for one, unless the mapping is a single one.
 */
int
iort_map_range(ACPI_IORT_ID_MAPPING *map, uint32_t off,
    struct iort_range *rid, struct iort_range *sid,
    struct gb10smmu_iort_error *err)
{
	int error;

	error = iort_id_range(map, off, rid, err);
	if (error != 0)
		return (error);
	sid->lo = map->OutputBase;
	if (map->Flags & ACPI_IORT_ID_SINGLE_MAPPING) {
		sid->hi = map->OutputBase;
		return (0);
	}
	if ((uint64_t)map->OutputBase + (rid->hi - rid->lo) > IORT_ID_MAX)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the ID mapping's stream IDs leave the ID space", off, 0,
		    0, map->IdCount));
	sid->hi = (uint64_t)map->OutputBase + (rid->hi - rid->lo);
	return (0);
}
