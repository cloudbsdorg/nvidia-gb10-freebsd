/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 */
/* Exercise the attach decisions with a PCI root complex and no RMR. */
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include "gb10smmu_iort_priv.h"
#include "gb10smmu_regs.h"

#define GPU_RID		0x100	/* PCI 01:00.0 */
#define HDA_SID		0x500	/* unrelated audio stream */
#define SMMU_BASE	0x100000UL	/* synthetic register window */

/* The stream-ID widths an SMMU may report in IDR1.SIDSIZE. */
#define SIDSIZE_SMALL	11	/* a SMMU that carries 11-bit stream IDs */
#define SIDSIZE_WIDE	16	/* one that carries 16 */

/* A stream ID that needs a table of more than 16 bits. */
#define WIDE_SID	0x10000

/* The width the fixture's stream IDs need: 0-0xffff is 16 bits. */
#define SID_BITS_IORT	16

/* The file the driver's own output is caught in. */
#define OUTFILE	"gb10smmu-stream-test.out"

static struct {
	uint64_t iort_base;
	u_long base;
	uint32_t gpu_sid;
	uint32_t gpu_rid;
	u_int strtab_log2;
	int mode, rmr, eats, enabled;
	uint32_t iort_model, iort_flags, iort_node, iort_holder;
	uint32_t iort_holder_type, iort_rid_lo, iort_rid_hi;
	int nsid, nrmrs;
	struct gb10smmu_sidrange sid[GB10SMMU_MAX_SIDRANGE];
} sc;

#include "stream.inc"

static int failures;

static void
check(int condition, const char *what)
{
	if (condition) {
		printf("ok   %s\n", what);
		return;
	}
	printf("FAIL %s\n", what);
	failures++;
}

/*
 * The driver says it when the firmware and the SMMU disagree about the
 * width of a stream ID.  The output is caught in a file for the call and
 * the file is read back.
 */
static int
output_says(const char *what, int (*call)(void))
{
	char buf[512];
	int saved;
	FILE *f;
	size_t n;

	fflush(stdout);
	saved = dup(STDOUT_FILENO);
	freopen(OUTFILE, "w", stdout);
	(void)call();
	fflush(stdout);
	dup2(saved, STDOUT_FILENO);
	close(saved);
	f = fopen(OUTFILE, "r");
	if (f == NULL)
		return (0);
	n = fread(buf, 1, sizeof(buf) - 1, f);
	buf[n] = '\0';
	fclose(f);
	return (strstr(buf, what) != NULL);
}

static int
size_with_small_sidsize(void)
{
	return (gb10smmu_size_strtab(0, SIDSIZE_SMALL));
}

/* The IORT of the fixture and the one mapping the stages change. */
static unsigned char table[sizeof(ACPI_TABLE_IORT) + 2 * sizeof(ACPI_IORT_NODE)
    + IORT_SMMUV3_DATASIZE + IORT_RC_DATASIZE +
    2 * sizeof(ACPI_IORT_ID_MAPPING)];
static ACPI_TABLE_IORT *hdr;
static ACPI_IORT_NODE *rc;
static ACPI_IORT_ID_MAPPING *map;
static struct gb10smmu_iort_query query = { .rid = GPU_RID };
static struct gb10smmu_iort out;

static void
build_fixture(void)
{
	ACPI_IORT_NODE *smmu;

	hdr = (void *)table;
	smmu = (void *)(hdr + 1);
	memcpy(hdr->Header.Signature, ACPI_SIG_IORT, sizeof(hdr->Header.Signature));
	hdr->Header.Length = sizeof(table);
	hdr->NodeOffset = sizeof(*hdr);
	hdr->NodeCount = 2;	/* SMMUv3 and PCI root complex */
	smmu->Type = ACPI_IORT_NODE_SMMU_V3;
	smmu->Length = sizeof(*smmu) + IORT_SMMUV3_DATASIZE;
	((ACPI_IORT_SMMU_V3 *)smmu->NodeData)->BaseAddress = SMMU_BASE;
	rc = (void *)(smmu->NodeData + IORT_SMMUV3_DATASIZE);
	rc->Type = ACPI_IORT_NODE_PCI_ROOT_COMPLEX;
	rc->MappingCount = 1;
	rc->MappingOffset = sizeof(*rc) + IORT_RC_DATASIZE;
	rc->Length = rc->MappingOffset + sizeof(*map);
	map = (void *)(rc->NodeData + IORT_RC_DATASIZE);
	map->OutputReference = hdr->NodeOffset;
	map->IdCount = UINT16_MAX;
}

/* Parse the fixture as it stands and adopt the answer: 0 when it parses. */
static int
parse_adopt(const char *what)
{
	int bad = gb10smmu_iort_parse(table, sizeof(table), &query, &out, NULL);

	check(!bad, what);
	if (!bad)
		iort_adopt(&out);
	return (bad);
}

static void
check_identity(void)
{
	sc.gpu_rid = GPU_RID;
	sc.mode = MODE_IDENTITY;
	check(gb10smmu_check_facts() == 0, "the register block is not refused");
	/*
	 * The table covers the stream IDs the IORT maps (0-0xffff), not the
	 * width the SMMU reports: a requester whose stream ID is not in the
	 * table faults, even when every other entry bypasses.
	 */
	check(gb10smmu_size_strtab(0, SIDSIZE_SMALL) == 0 &&
	    sc.strtab_log2 == SID_BITS_IORT,
	    "the table covers the IORT's stream IDs, not SIDSIZE");
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == 0 &&
	    sc.strtab_log2 == SID_BITS_IORT,
	    "the table is the same for a SMMU that carries 16-bit IDs");
	check(output_says("disagree about the width of a stream ID",
	    size_with_small_sidsize),
	    "a SMMU narrower than the IORT's stream IDs is said");
	/* In the identity mode only the GPU's own function is translated. */
	check(sid_is_gpu(GPU_RID) && !sid_is_gpu(HDA_SID) &&
	    !sid_is_gpu(GPU_RID + 1),
	    "in the identity mode only the GPU's own stream is translated");
}

static void
check_trap(void)
{
	/* In the trap mode the whole device is, so its DMA is trapped too. */
	sc.mode = MODE_TRAP;
	check(gb10smmu_size_strtab(0, SIDSIZE_SMALL) == EINVAL,
	    "trap refuses an unrepresentable range");
	sc.sid[0].lo = GPU_RID + 1;
	sc.sid[0].hi = GPU_RID;
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == EINVAL,
	    "reversed mappings are refused");
	iort_adopt(&out);
	sc.gpu_sid = 0;
	sc.gpu_rid = GPU_RID + 1;
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == EINVAL,
	    "trap cannot wrap the sibling base");
	sc.gpu_sid = UINT16_MAX;
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == EINVAL,
	    "trap covers the last sibling too");
	sc.gpu_rid = GPU_RID;
	iort_adopt(&out);
	check(sid_is_gpu(GPU_RID) && sid_is_gpu(GPU_RID + 1) &&
	    !sid_is_gpu(GPU_RID + 8),
	    "in the trap mode the sibling functions of the device are too");
	sc.mode = MODE_IDENTITY;
}

static int
check_remap(void)
{
	/* Translate a nonzero input base to the last PCI-sized SID. */
	map->InputBase = GPU_RID - 1;
	map->IdCount = 1;
	map->OutputBase = UINT16_MAX - 1;
	if (parse_adopt("the remapped fixture parses"))
		return (1);
	check(sid_is_gpu(UINT16_MAX) && !sid_is_gpu(GPU_RID),
	    "the requester's offset in the range is added to the output base");
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == 0 &&
	    sc.strtab_log2 == SID_BITS_IORT,
	    "the remapped range still needs the same table");
	return (0);
}

static int
check_wide(void)
{
	/* A stream ID beyond the PCI segment's width is refused. */
	map->InputBase = GPU_RID;
	map->IdCount = 0;
	map->OutputBase = WIDE_SID;
	if (parse_adopt("the wide fixture parses"))
		return (1);
	check(gb10smmu_size_strtab(0, SIDSIZE_WIDE) == EINVAL,
	    "a stream ID above the PCI segment's width is refused");
	return (0);
}

static void
check_ambiguous(void)
{
	/*
	 * Two mappings that cover the GPU's requester ID and lead to the
	 * same SMMU with different stream IDs are a table that contradicts
	 * itself: the parser says so instead of choosing.
	 */
	map->InputBase = 0;
	map->IdCount = UINT16_MAX;
	map->OutputBase = 0;
	rc->MappingCount = 2;
	rc->Length = rc->MappingOffset + 2 * sizeof(*map);
	map[1].OutputReference = hdr->NodeOffset;
	map[1].InputBase = 0;
	map[1].IdCount = UINT16_MAX;
	map[1].OutputBase = 0x100;
	check(gb10smmu_iort_parse(table, sizeof(table), &query, &out, NULL) ==
	    GB10SMMU_IORT_EAMBIG,
	    "one requester ID with two stream IDs is refused");
}

int
main(void)
{
	build_fixture();
	if (gb10smmu_iort_parse(table, sizeof(table), &query, &out, NULL) ||
	    out.nsid != 1 || out.sid[0].lo != 0 || out.sid[0].hi != UINT16_MAX ||
	    out.nrmr_total != 0) {
		check(0, "the fixture parses: one range of 0-0xffff, no memory");
		return (failures);
	}
	check(1, "the fixture parses: one range of 0-0xffff, no memory");
	iort_adopt(&out);
	check_identity();
	check_trap();
	if (check_remap() || check_wide())
		return (failures);
	check_ambiguous();
	return (failures);
}
