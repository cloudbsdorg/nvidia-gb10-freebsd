/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_iort_read.c - what the IORT says about the GPU, read through gb10smmu_iort.c
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

/*
 * iort_query - the question the IORT is asked.
 *
 * The question is about the GPU the machine has: its PCI segment number
 * and its PCI requester ID come from the device tree, so the table is
 * read for that device and for no other.  The loader variables override
 * them for a machine whose firmware describes the GPU somewhere else.
 */
static int
iort_query(struct gb10smmu_iort_query *query)
{
	int seg, rid;

	seg = (int)sc.gpu_seg;
	rid = (int)sc.gpu_rid;
	TUNABLE_INT_FETCH("gb10smmu.seg", &seg);
	TUNABLE_INT_FETCH("gb10smmu.rid", &rid);
	if (seg < 0 || rid < 0) {
		printf("gb10smmu: the segment and requester ID of the GPU must "
		    "not be negative\n");
		return (EINVAL);
	}
	query->seg = (uint32_t)seg;
	query->rid = (uint32_t)rid;
	return (0);
}

/*
 * iort_parse - the facts in the table.
 *
 * The number of RMR regions comes from the table, so the array they go
 * into is sized from it: the first pass counts them and says how many
 * there are, the second one fills them.
 */
static int
iort_parse(ACPI_TABLE_HEADER *hdr, const struct gb10smmu_iort_query *query,
    struct gb10smmu_iort *out, struct gb10smmu_iort_error *err)
{
	int error;

	memset(out, 0, sizeof(*out));
	for (;;) {
		memset(err, 0, sizeof(*err));
		/*
		 * The length of the table is the length its own header says:
		 * ACPICA read the table from the firmware with that length,
		 * so the copy the parser is given is that long, and the
		 * parser's bounds are the ones that keep it inside it.
		 */
		error = gb10smmu_iort_parse(hdr, hdr->Length, query, out,
		    err);
		if (error != GB10SMMU_IORT_ETOOBIG || out->nrmr_total == 0)
			return (error);
		free(sc.rmrs, M_GB10SMMU);
		/*
		 * malloc() with M_WAITOK does not fail: it waits for the
		 * memory.  There is no error path here to hide another one.
		 */
		sc.rmrs = malloc(sizeof(struct gb10smmu_rmr) * out->nrmr_total,
		    M_GB10SMMU, M_WAITOK | M_ZERO);
		out->rmr = sc.rmrs;
		out->nrmr_max = out->nrmr_total;
	}
}

/*
 * iort_adopt - the facts the table gave, in the module's own place.
 */
static void
iort_adopt(const struct gb10smmu_iort *out)
{
	int i;

	sc.iort_base = out->smmu_base;
	sc.iort_model = out->smmu_model;
	sc.iort_flags = out->smmu_flags;
	sc.iort_node = out->smmu_node;
	sc.iort_holder = out->holder_node;
	sc.iort_holder_type = out->holder_type;
	sc.iort_rid_lo = out->rid_lo;
	sc.iort_rid_hi = out->rid_hi;
	sc.gpu_sid = out->gpu_sid;
	sc.nsid = out->nsid;
	for (i = 0; i < out->nsid; i++)
		sc.sid[i] = out->sid[i];
	sc.nrmrs = out->nrmr;
}

/*
 * iort_report - what the table said.
 */
static void
iort_report(void)
{
	int i;

	printf("gb10smmu: IORT SMMUv3 node at %#x: base %#lx model %#x "
	    "flags %#x\n", sc.iort_node, (u_long)sc.iort_base,
	    sc.iort_model, sc.iort_flags);
	printf("gb10smmu: IORT node at %#x (type %#x) holds the GPU: "
	    "requester IDs %#x-%#x\n", sc.iort_holder, sc.iort_holder_type,
	    sc.iort_rid_lo, sc.iort_rid_hi);
	for (i = 0; i < sc.nsid; i++)
		printf("gb10smmu: IORT ID mapping %d: stream IDs %#x-%#x\n", i,
		    sc.sid[i].lo, sc.sid[i].hi);
	for (i = 0; i < sc.nrmrs; i++)
		printf("gb10smmu: IORT RMR %d: %#jx+%#jx\n", i,
		    (uintmax_t)sc.rmrs[i].base, (uintmax_t)sc.rmrs[i].length);
	if (sc.nrmrs == 0)
		printf("gb10smmu: the IORT reserves no memory for the GPU\n");
}

/*
 * read_iort - the GPU's facts, out of the ACPI IORT table.
 *
 * The table is read by the parser in gb10smmu_iort.c, which bounds every
 * read and fails on anything it cannot make sense of.  Every failure here
 * stops the module: it does not attach with half an answer.
 */
int
read_iort(void)
{
	ACPI_TABLE_HEADER *hdr = NULL;
	struct gb10smmu_iort out;
	struct gb10smmu_iort_error err;
	struct gb10smmu_iort_query query;
	int error;

	error = iort_query(&query);
	if (error != 0)
		return (error);

	if (!ACPI_SUCCESS(AcpiGetTable(ACPI_SIG_IORT, 1, &hdr)) ||
	    hdr == NULL) {
		printf("gb10smmu: refusing to attach: this firmware does not "
		    "expose the ACPI IORT the SMMU facts come from; use "
		    "firmware that exposes it before loading nvidia.ko\n");
		return (ENXIO);
	}

	error = iort_parse(hdr, &query, &out, &err);
	if (error != GB10SMMU_IORT_OK) {
		printf("gb10smmu: refusing to attach: the IORT cannot be used: "
		    "%s (node %#x, type %#x, length %u, value %ju, seen %u)\n",
		    err.what != NULL ? err.what : "it does not make sense",
		    err.node, err.node_type, err.node_len,
		    (uintmax_t)err.value, err.seen);
		printf("gb10smmu: the module programs the SMMU the machine's "
		    "own table describes: use firmware that describes it, or "
		    "set gb10smmu.seg and gb10smmu.rid when the firmware "
		    "describes the GPU somewhere else; report the line above "
		    "with the table (acpidump -t)\n");
		free(sc.rmrs, M_GB10SMMU);
		sc.rmrs = NULL;
		AcpiPutTable(hdr);
		return (EINVAL);
	}
	iort_adopt(&out);
	iort_report();
	AcpiPutTable(hdr);
	return (0);
}

