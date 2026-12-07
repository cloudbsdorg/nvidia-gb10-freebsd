/*
 * Copyright (c) 2026 Dave Cottlehuber
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_iort_priv.h - what the files of the IORT parser share
 */
#ifndef _GB10SMMU_IORT_PRIV_H_
#define	_GB10SMMU_IORT_PRIV_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#endif

#include "gb10smmu_iort.h"

/* How many nodes may hold the GPU's mappings. */
#define	MAX_HOLDERS	8

/*
 * How many bytes of node-specific data each kind of node carries.  These
 * are the extents of the fields, not sizeof(): the C structures in
 * actbl2.h end in a flexible array member and in tail padding, and the
 * fields themselves are what the node has to hold.
 */
#define	IORT_RC_DATASIZE	20	/* root complex: to PasidCapabilities */
#define	IORT_SMMUV3_DATASIZE	52	/* SMMUv3: to IdMappingIndex */
#define	IORT_RMR_DATASIZE	12	/* RMR: to RmrOffset */

/* The largest ID an IORT can name: the IDs are 32 bits wide. */
#define	IORT_ID_MAX	0xffffffffU

struct iort_ctx {
	char		*base;		/* the table */
	size_t		len;		/* the bytes of the table we may read */
	uint32_t	first;		/* the offset of the first node */
	uint32_t	count;		/* the nodes the table claims */
	uint32_t	seen;		/* the nodes we walked */
};

/*
 * A range of IDs: the first of it and the last of it, both inclusive.
 */
struct iort_range {
	uint64_t	lo;
	uint64_t	hi;
};


/*
 * What one parse carries: the table, the question, the answer, and the
 * nodes that hold the GPU's mappings.
 */
struct iort_parse {
	struct iort_ctx			c;
	const struct gb10smmu_iort_query *query;
	struct gb10smmu_iort		*out;
	struct gb10smmu_iort_error	*err;
	uint32_t			holders[MAX_HOLDERS];
	int				nholders;
	uint32_t			gpu_smmu;
	int				have_smmu;
	uint64_t			rid_lo;
	uint64_t			rid_hi;
	int				have_rid;
};

/*
 * What one ID mapping says.
 */
struct iort_mapinfo {
	struct iort_range	rid;		/* the requester IDs */
	struct iort_range	sid;		/* the stream IDs */
	uint32_t		next;		/* the stream ID it leads to */
	int			covers;		/* does it cover the GPU's ID? */
};

/*
 * What one node of the table is handed to.
 */
typedef int iort_walk_fn(struct iort_parse *p, uint32_t off,
    ACPI_IORT_NODE *node, ACPI_IORT_ID_MAPPING *maps);

int iort_err(struct gb10smmu_iort_error *err, int code, const char *what, uint32_t node, uint32_t node_len, uint32_t node_type, uint64_t value);
int iort_err_count(struct gb10smmu_iort_error *err, int code, const char *what, uint32_t off, uint32_t expected, uint32_t seen);
int iort_node_at(const struct iort_ctx *c, uint32_t off, ACPI_IORT_NODE **nodep, struct gb10smmu_iort_error *err);
int iort_maps_at(ACPI_IORT_NODE *node, uint32_t off, ACPI_IORT_ID_MAPPING **mapsp, struct gb10smmu_iort_error *err);
int iort_nodedata(ACPI_IORT_NODE *node, uint32_t off, size_t size, const void **datap, struct gb10smmu_iort_error *err);
int iort_resolve_range(const struct iort_ctx *c, uint32_t ref, struct iort_range in, struct iort_range *out, uint32_t *smmu_off, int depth, struct gb10smmu_iort_error *err);
int iort_holder(const uint32_t *holders, int nholders, uint32_t off);
int iort_map_range(ACPI_IORT_ID_MAPPING *map, uint32_t off, struct iort_range *rid, struct iort_range *sid, struct gb10smmu_iort_error *err);
int iort_read_root_complex(ACPI_IORT_NODE *node, uint32_t off, const ACPI_IORT_ROOT_COMPLEX **rcp, struct gb10smmu_iort_error *err);
int iort_read_smmuv3(ACPI_IORT_NODE *node, uint32_t off, const ACPI_IORT_SMMU_V3 **smmup, struct gb10smmu_iort_error *err);
int iort_read_rmr(ACPI_IORT_NODE *node, uint32_t off, const ACPI_IORT_RMR **rmrp, struct gb10smmu_iort_error *err);
int iort_read_rmr_descs(ACPI_IORT_NODE *node, uint32_t off, const ACPI_IORT_RMR *rmr, const ACPI_IORT_RMR_DESC **descp, struct gb10smmu_iort_error *err);
int iort_read_node(struct iort_ctx *c, uint32_t off, ACPI_IORT_NODE **nodep, ACPI_IORT_ID_MAPPING **mapsp, struct gb10smmu_iort_error *err);
int iort_map_info(ACPI_IORT_ID_MAPPING *map, uint32_t off, const struct gb10smmu_iort_query *query, struct iort_mapinfo *info, struct gb10smmu_iort_error *err);
int iort_add_holder(struct iort_parse *p, uint32_t off, ACPI_IORT_NODE *node);
int iort_all_zero(const char *p, size_t len);

#endif /* !_GB10SMMU_IORT_PRIV_H_ */
