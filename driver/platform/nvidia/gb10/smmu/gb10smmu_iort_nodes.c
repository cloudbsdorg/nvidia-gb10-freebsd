/*
 * Copyright (c) 2026 Dave Cottlehuber
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_iort_nodes.c - the reads of each kind of IORT node
 */
#include "gb10smmu_iort_priv.h"


/*
 * iort_read_root_complex - the data of a root complex node.
 *
 * The data is bounded by the node's own length, and the caller acts on the
 * error: a node that claims more than it holds is a table that does not
 * make sense.
 */
int
iort_read_root_complex(ACPI_IORT_NODE *node, uint32_t off,
    const ACPI_IORT_ROOT_COMPLEX **rcp, struct gb10smmu_iort_error *err)
{
	const void *data;
	int error;

	error = iort_nodedata(node, off, IORT_RC_DATASIZE, &data, err);
	if (error != 0)
		return (error);
	*rcp = data;
	return (0);
}

/*
 * iort_read_smmuv3 - the data of an SMMUv3 node.
 */
int
iort_read_smmuv3(ACPI_IORT_NODE *node, uint32_t off,
    const ACPI_IORT_SMMU_V3 **smmup, struct gb10smmu_iort_error *err)
{
	const void *data;
	int error;

	error = iort_nodedata(node, off, IORT_SMMUV3_DATASIZE, &data, err);
	if (error != 0)
		return (error);
	*smmup = data;
	return (0);
}

/*
 * iort_read_rmr - the data of an RMR node.
 */
int
iort_read_rmr(ACPI_IORT_NODE *node, uint32_t off,
    const ACPI_IORT_RMR **rmrp, struct gb10smmu_iort_error *err)
{
	const void *data;
	int error;

	error = iort_nodedata(node, off, IORT_RMR_DATASIZE, &data, err);
	if (error != 0)
		return (error);
	*rmrp = data;
	return (0);
}

/*
 * iort_read_rmr_descs - the RMR descriptor array of an RMR node.
 *
 * The array sits at RmrOffset from the start of the node and must fit in
 * the node: the count times the size of a descriptor, added to the offset,
 * must not pass the end of the node.
 */
int
iort_read_rmr_descs(ACPI_IORT_NODE *node, uint32_t off,
    const ACPI_IORT_RMR *rmr, const ACPI_IORT_RMR_DESC **descp,
    struct gb10smmu_iort_error *err)
{
	if (rmr->RmrOffset < sizeof(ACPI_IORT_NODE))
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the RMR array overlaps the node header", off, node->Length,
		    node->Type, rmr->RmrOffset));
	if ((uint64_t)rmr->RmrOffset + (uint64_t)rmr->RmrCount *
	    sizeof(ACPI_IORT_RMR_DESC) > (uint64_t)node->Length)
		return (iort_err(err, GB10SMMU_IORT_EFORMAT,
		    "the RMR array does not fit in the node", off, node->Length,
		    node->Type, rmr->RmrCount));
	*descp = (const ACPI_IORT_RMR_DESC *)((const char *)node +
	    rmr->RmrOffset);
	return (0);
}

/*
 * iort_read_node - the node at an offset, and its ID mapping array.
 *
 * Every node's mapping array is checked, whether the node is one we use.
 */
int
iort_read_node(struct iort_ctx *c, uint32_t off, ACPI_IORT_NODE **nodep,
    ACPI_IORT_ID_MAPPING **mapsp, struct gb10smmu_iort_error *err)
{
	ACPI_IORT_NODE *node;
	int error;

	error = iort_node_at(c, off, &node, err);
	if (error != 0)
		return (error);
	c->seen++;
	error = iort_maps_at(node, off, mapsp, err);
	if (error != 0)
		return (error);
	*nodep = node;
	return (0);
}


/*
 * iort_map_info - read one ID mapping.
 *
 * The mapping says which requester IDs it covers and which stream IDs they
 * become, whether it covers the GPU's requester ID, and the stream ID it
 * leads to: the output base, plus the offset of the GPU's requester ID
 * unless the mapping is a single one.
 *
 * A mapping whose count does not describe a range is refused: the caller
 * must not act on half of a mapping.
 */
int
iort_map_info(ACPI_IORT_ID_MAPPING *map, uint32_t off,
    const struct gb10smmu_iort_query *query, struct iort_mapinfo *info,
    struct gb10smmu_iort_error *err)
{
	int error;

	error = iort_map_range(map, off, &info->rid, &info->sid, err);
	if (error != 0)
		return (error);
	info->covers = ((uint64_t)query->rid >= info->rid.lo &&
	    (uint64_t)query->rid <= info->rid.hi);
	info->next = (uint32_t)info->sid.lo;
	if ((map->Flags & ACPI_IORT_ID_SINGLE_MAPPING) == 0 && info->covers)
		info->next += query->rid - map->InputBase;
	return (0);
}

/*
 * iort_add_holder - remember a node that holds the GPU's mappings.
 */
int
iort_add_holder(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node)
{
	if (iort_holder(p->holders, p->nholders, off))
		return (0);
	if (p->nholders == MAX_HOLDERS)
		return (iort_err(p->err, GB10SMMU_IORT_ETOOBIG,
		    "too many nodes hold the mappings", off, node->Length,
		    node->Type, p->nholders));
	p->holders[p->nholders++] = off;
	return (0);
}


/*
 * iort_all_zero - are these bytes all zero?
 *
 * What is left of a table after its nodes is the padding of the table, and
 * padding is zero.  Anything else is a node the header does not count.
 */
int
iort_all_zero(const char *p, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++) {
		if (p[i] != 0)
			return (0);
	}
	return (1);
}
