/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_init.c - the steps of the attach and the unwind that gives them back
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

/*
 * gb10smmu_tunables - the tunables, and whether they make sense.
 */
int
gb10smmu_tunables(void)
{
	sc.rmr = 1;
	sc.eats = EATS_FULL_ATS;
	TUNABLE_INT_FETCH("gb10smmu.rmr", &sc.rmr);
	TUNABLE_INT_FETCH("gb10smmu.eats", &sc.eats);
	TUNABLE_INT_FETCH("gb10smmu.mode", &sc.mode);
	if (sc.mode != MODE_TRAP && sc.mode != MODE_IDENTITY) {
		printf("gb10smmu: refusing to attach: set "
		    "gb10smmu.mode=\"2\" in loader.conf before loading "
		    "gb10smmu.ko (make configure writes it); 1 is the trap "
		    "mode, 2 the identity mode\n");
		return (EINVAL);
	}
	if (sc.eats < EATS_ABORT || sc.eats > EATS_MAX) {
		printf("gb10smmu: refusing to attach: gb10smmu.eats must be "
		    "0, 1 or 2: fix the value in loader.conf and load the "
		    "module again\n");
		return (EINVAL);
	}
	return (0);
}

/*
 * gb10smmu_before_nvidia - the module must be in front of the GPU.
 *
 * The GPU translates its addresses while its firmware starts, so the
 * module has to be attached before the nvidia driver is.
 */
int
gb10smmu_before_nvidia(void)
{
	if (nvidia_attached()) {
		printf("gb10smmu: refusing to attach: the nvidia driver is "
		    "already attached to the GPU; load gb10smmu.ko before "
		    "nvidia.ko, or unload the driver first (kldunload nvidia) "
		    "and load this module before it is loaded again\n");
		return (EBUSY);
	}
	return (0);
}

/*
 * gb10smmu_facts - the facts come from the device.
 */
int
gb10smmu_facts(void)
{
	int error;

	error = read_iort();
	if (error != 0)
		return (error);
	cross_check();
	return (0);
}

/*
 * gb10smmu_check_facts - the facts the module needs before it touches the
 * SMMU: the register block it maps, which the IORT gives.
 */
int
gb10smmu_check_facts(void)
{
	if (sc.iort_base == 0) {
		printf("gb10smmu: the IORT gives the SMMU no base address: "
		    "refusing to attach\n");
		return (EINVAL);
	}
	sc.base = (u_long)sc.iort_base;
	return (0);
}

/*
 * gb10smmu_unmap_regs - the SMMU's register window.
 */
static void
gb10smmu_unmap_regs(void)
{
	if (sc.va == NULL)
		return;
	pmap_unmapdev(sc.va, MAPSIZE);
	sc.va = NULL;
}

/*
 * gb10smmu_free_l2 - the level-2 table's index.
 */
static void
gb10smmu_free_l2(void)
{
	if (sc.l2 == NULL)
		return;
	free(sc.l2, M_GB10SMMU);
	sc.l2 = NULL;
}

/*
 * gb10smmu_unwind - give back what the load path took, up to a rung.
 *
 * The order is the order the load path takes them in: the tables, then
 * the register window, then the level-2 index, then the memory regions.
 * A rung the load path never reached is given back as nothing: every
 * helper below is safe to call on a module that never took it.
 */
void
gb10smmu_unwind(int rung)
{
	if (rung >= UNWIND_TABLES)
		free_tables();
	if (rung >= UNWIND_REGS)
		gb10smmu_unmap_regs();
	if (rung >= UNWIND_L2)
		gb10smmu_free_l2();
	if (rung >= UNWIND_FACTS)
		free_rmrs();
}

/*
 * gb10smmu_alloc_l2 - the level-2 table's index.
 */
int
gb10smmu_alloc_l2(void)
{
	/*
	 * malloc() with M_WAITOK does not fail: it waits for the memory.
	 * There is no error path here to hide another one.
	 */
	sc.l2 = malloc(sizeof(uint64_t *) * L1_ENTRIES, M_GB10SMMU,
	    M_WAITOK | M_ZERO);
	return (0);
}

/*
 * gb10smmu_map_regs - the SMMU's registers.
 */
int
gb10smmu_map_regs(void)
{
	sc.va = pmap_mapdev(sc.base, MAPSIZE);
	if (sc.va == NULL)
		return (ENOMEM);
	return (0);
}

/*
 * gb10smmu_check_fresh - the SMMU must be off and idle.
 *
 * An SMMU that is already enabled, that has no stage-2 translation, or
 * that has preset tables and queues is not ours to touch.
 */
int
gb10smmu_check_fresh(void)
{
	if (rd4(R_CR0) != 0) {
		printf("gb10smmu: the SMMU is already enabled; not touching "
		    "it: the module does not take an SMMU that is in use, so "
		    "leave it alone or unload what enabled it\n");
		return (EBUSY);
	}
	if ((rd4(R_IDR0) & IDR0_S2P) == 0) {
		printf("gb10smmu: the SMMU has no stage 2 translation; not "
		    "touching it: there is nothing for this module to "
		    "program\n");
		return (EBUSY);
	}
	if ((rd4(R_IDR1) & (IDR1_TABLES_PRESET | IDR1_QUEUES_PRESET)) != 0) {
		printf("gb10smmu: the SMMU has preset tables or queues; not "
		    "touching it: the module does not take over tables "
		    "another driver or the firmware programmed\n");
		return (EBUSY);
	}
	return (0);
}

/*
 * gb10smmu_check_coherent - the SMMU must walk memory coherently.
 *
 * IDR0.COHACC (IHI 0070) says whether the SMMU's accesses to the stream
 * table, the queues and the stage-2 tables are coherent with the CPUs'
 * caches.  This module allocates all of them as ordinary write-back
 * cacheable memory and asks for write-back, inner-shareable accesses in
 * CR1, and it does no cache maintenance: on an SMMU that is not coherent
 * it would walk stale tables and the CPU would read stale events.  The
 * ACPI IORT may override a clear COHACC for an SMMU that is coherent on
 * the platform (SMMUv3 node flag COHACC Override), and that is honoured.
 *
 * The module refuses rather than cleaning and invalidating: the tables are
 * written once, but the event queue is written by the SMMU and read by
 * the CPU, so a correct non-coherent path needs a clean of every table
 * and an invalidate of every event slot, or non-cacheable mappings and a
 * CR1 that says so.  That is a second, untested path for hardware this
 * module is not known to meet: the GB10's SMMU is coherent (its IORT and
 * IDR0 say so, and the platform is a cache-coherent Arm system), so a
 * non-coherent report means the wrong SMMU or a wrong base address.
 */
int
gb10smmu_check_coherent(void)
{
	if ((rd4(R_IDR0) & IDR0_COHACC) == 0 &&
	    (sc.iort_flags & ACPI_IORT_SMMU_V3_COHACC_OVERRIDE) == 0) {
		printf("gb10smmu: the SMMU does not report coherent access "
		    "(IDR0.COHACC is clear and the IORT does not override "
		    "it); not touching it: the module keeps its tables in "
		    "cacheable memory and does no cache maintenance, so it "
		    "would walk stale tables; check that the IORT base "
		    "address is the GB10's SMMU\n");
		return (ENODEV);
	}
	return (0);
}

/*
 * sid_bits - the number of bits a stream ID needs: the bits of its last ID.
 */
static u_int
sid_bits(uint32_t sid)
{
	u_int bits = 0;

	while (bits < SID_BITS_MAX && (1u << bits) <= sid)
		bits++;
	return (bits);
}

/*
 * strtab_bytes - the size of a stream table of the given width.
 *
 * One entry is eight doublewords, as in FreeBSD's own stream table
 * (STRTAB_STE_DWORDS in sys/arm64/iommu/smmureg.h).
 */
static size_t
strtab_bytes(u_int bits)
{
	return (((size_t)1 << bits) * STE_DWORDS * sizeof(uint64_t));
}

/*
 * gb10smmu_size_strtab - the size of the linear stream table.
 *
 * IHI 0070 section 3.3.1: a stream ID that is not in the table faults,
 * even when every other entry of the table bypasses.  The table has to
 * cover every stream ID a requester on this segment can present, and
 * the IORT says which those are: the stream-ID ranges of the mappings
 * that lead to this SMMU.  The GB10's root complex maps its requester
 * IDs onto 0-0xffff, so the table has 65536 entries of 64 bytes: 4 MiB.
 *
 * A two-level table (IDR0.ST_LVL, IHI 0070 section 3.3.2) is smaller
 * only when the stream IDs in use are sparse: the second-level table is
 * allocated for the block a stream ID falls in.  The IORT gives the
 * GPU's own stream ID and not the ones of the other requesters on the
 * segment, so every block of the range would have to be there anyway,
 * and a two-level table would cost more than the linear one.  A linear
 * table is also the one every SMMU supports.
 *
 * IDR1.SIDSIZE says how many bits of stream ID this SMMU carries.  A
 * table wider than that is harmless (those entries are never used) and
 * a table narrower than the IORT's range would fault the requesters
 * that use it, so the IORT decides the size.  When the two disagree the
 * module says so: the firmware maps stream IDs the SMMU cannot carry.
 */
static int
gb10smmu_size_strtab(uint32_t idr0, uint32_t idr1)
{
	uint32_t max_sid = 0;
	u_int need, sidsize, lvl;
	int i;

	for (i = 0; i < sc.nsid; i++) {
		if (sc.sid[i].lo > sc.sid[i].hi)
			return (EINVAL);
		if (sc.sid[i].hi > max_sid)
			max_sid = sc.sid[i].hi;
	}
	need = sid_bits(max_sid);
	if (need > SID_TABLE_BITS_MAX) {
		printf("gb10smmu: the IORT maps stream IDs up to %#x, which "
		    "need a %u-bit stream table (%zu KiB): refusing to "
		    "attach\n", max_sid, need, strtab_bytes(need) / 1024);
		return (EINVAL);
	}
	sc.strtab_log2 = need;
	if (sc.gpu_sid >= (1u << sc.strtab_log2)) {
		printf("gb10smmu: the GPU's stream ID %#x is not in the "
		    "%u-entry stream table the IORT's stream IDs need: "
		    "refusing to attach\n", sc.gpu_sid,
		    1u << sc.strtab_log2);
		return (EINVAL);
	}
	sidsize = idr1 & IDR1_SIDSIZE_MASK;
	lvl = (idr0 & IDR0_ST_LVL_M) >> IDR0_ST_LVL_S;
	printf("gb10smmu: stream table: %u entries (%zu KiB) for the stream "
	    "IDs 0-%#x the IORT maps; this SMMU carries %u-bit stream IDs "
	    "(IDR1.SIDSIZE), IDR0.ST_LVL %u (%s a two-level stream table)\n",
	    1u << sc.strtab_log2, strtab_bytes(sc.strtab_log2) / 1024,
	    max_sid, sidsize, lvl, (idr0 & IDR0_ST_LVL_2LEVEL) != 0 ?
	    "supports" : "does not support");
	if (sc.mode == MODE_TRAP) {
		enum { function_mask = 7 };
		uint32_t function = sc.gpu_rid & function_mask;

		if (sc.gpu_sid < function || sc.gpu_sid - function +
		    function_mask >= (1u << sc.strtab_log2))
			return (EINVAL);
	}
	if (need > sidsize) {
		printf("gb10smmu: the IORT maps stream IDs up to %#x (%u bits) "
		    "and this SMMU carries %u-bit stream IDs (IDR1.SIDSIZE): "
		    "the table is wide enough for the IORT, but the firmware "
		    "and the SMMU disagree about the width of a stream ID\n",
		    max_sid, need, sidsize);
		if (sc.mode == MODE_TRAP || sid_bits(sc.gpu_sid) > sidsize)
			return (EINVAL);
	}
	return (0);
}

/*
 * gb10smmu_alloc_tables - the stream table and the queues.
 */
int
gb10smmu_alloc_tables(void)
{
	if (gb10smmu_size_strtab(rd4(R_IDR0), rd4(R_IDR1)) != 0)
		return (EINVAL);
	sc.strtab = alloc_tbl(strtab_bytes(sc.strtab_log2));
	sc.cmdq = alloc_tbl(PAGE_SIZE);
	sc.evtq = alloc_tbl((size_t)EVT_BYTES << EVTQ_LOG2);
	if (sc.strtab == NULL || sc.cmdq == NULL || sc.evtq == NULL) {
		printf("gb10smmu: no memory for the stream table or the "
		    "queues: refusing to attach; free memory (or reboot) "
		    "and load gb10smmu.ko again\n");
		return (ENOMEM);
	}
	return (0);
}

/*
 * gb10smmu_stage2 - the stage-2 table.
 */
int
gb10smmu_stage2(void)
{
	int error;

	error = build_s2();
	if (error != 0) {
		printf("gb10smmu: the stage-2 table could not be built: the "
		    "SMMU is left disabled; the line above says why: fix "
		    "that, then load gb10smmu.ko again\n");
		return (error);
	}
	return (0);
}

/*
 * gb10smmu_fill_strtab - one entry per stream.
 *
 * The GPU's streams are translated; every other stream is bypassed.
 *
 * The size of the stage-2 output range (STE2.S2T0SZ, bits 37:32) is
 * written as 25.  Its encoding is the one of IHI 0070, and it has not
 * been confirmed against the silicon: FreeBSD programs no stage 2, so
 * there is no local reference for it (sys/arm64/iommu/smmureg.h names the
 * field and its place in the word, and nothing more).  The table below
 * covers 512 GiB (L1_ENTRIES entries of one GiB), so the value and the
 * table have to agree; the value is the one this module has always used,
 * and it is the one to confirm before the module is relied on.
 */
void
gb10smmu_fill_strtab(void)
{
	uint64_t ste0, ste1, ste2, ste3;
	u_long sid;

	ste0 = STE0_V | (STE_CONFIG_S2 << STE0_CONFIG_SHIFT);
	ste1 = STE1_SHCFG_INCOMING;
	ste1 |= (uint64_t)sc.eats << STE1_EATS_SHIFT;
	ste2 = STE2_S2VMID |
	    ((uint64_t)STE2_S2T0SZ_512GIB << STE2_S2T0SZ_SHIFT) |
	    STE2_S2SL0_L1 | STE2_S2IR0_WB | STE2_S2OR0_WB |
	    STE2_S2SH0_ISH | STE2_S2PS_40 | STE2_S2AA64 | STE2_S2R;
	ste3 = vtophys(sc.l1) & STE3_S2TTB_MASK;
	for (sid = 0; sid < (1u << sc.strtab_log2); sid++) {
		uint64_t *s = &sc.strtab[sid * STE_DWORDS];

		if (sid_is_gpu(sid)) {
			s[0] = ste0; s[1] = ste1; s[2] = ste2; s[3] = ste3;
		} else {
			s[0] = STE0_V | (STE_CONFIG_BYPASS << STE0_CONFIG_SHIFT);
			s[1] = STE1_SHCFG_INCOMING;
		}
	}
	wmb();
}

/*
 * gb10smmu_program - the tables and the queues.
 */
void
gb10smmu_program(void)
{
	wr4(R_IRQ_CTRL, 0);
	/* Tables and queues: inner shareable, write-back cacheable. */
	wr4(R_CR1, (CR1_SH_ISH << CR1_TABLE_SH_SHIFT) |
	    (CR1_CACHE_WB << CR1_TABLE_OC_SHIFT) |
	    (CR1_CACHE_WB << CR1_TABLE_IC_SHIFT) |
	    (CR1_SH_ISH << CR1_QUEUE_SH_SHIFT) |
	    (CR1_CACHE_WB << CR1_QUEUE_OC_SHIFT) |
	    (CR1_CACHE_WB << CR1_QUEUE_IC_SHIFT));
	wr4(R_CR2, CR2_PTM | CR2_RECINVSID);
	wr8(R_STRTAB_BASE, vtophys(sc.strtab) | BASE_RA);
	wr4(R_STRTAB_CFG, sc.strtab_log2);		/* linear */
	wr8(R_CMDQ_BASE, vtophys(sc.cmdq) | BASE_RA | CMDQ_LOG2);
	wr4(R_CMDQ_PROD, 0);
	wr4(R_CMDQ_CONS, 0);
	wr8(R_EVENTQ_BASE, vtophys(sc.evtq) | BASE_RA | EVTQ_LOG2);
	wr4(R_EVENTQ_PROD, 0);
	wr4(R_EVENTQ_CONS, 0);
}

/*
 * gb10smmu_enable - turn the SMMU on.
 *
 * The command queue first, then the event queue, then the SMMU itself:
 * each step waits for the one before it.  A step that fails leaves the
 * SMMU in global bypass.
 */
int
gb10smmu_enable(void)
{
	int error;

	error = cr0_set(CR0_CMDQEN);
	if (error == 0) {
		cmd_put(CMD_CFGI_STE_RANGE, CMD_CFGI_RANGE_ALL);
		cmd_put(CMD_TLBI_NSNH_ALL, 0);
		error = cmd_flush();
	}
	if (error == 0)
		error = cr0_set(CR0_CMDQEN | CR0_EVENTQEN);
	if (error == 0)
		error = cr0_set(CR0_CMDQEN | CR0_EVENTQEN | CR0_SMMUEN);
	if (error != 0) {
		/* Back to global bypass.  The module does not load, so the
		 * tables and the mapping go with it. */
		wr4(R_CR0, 0);
		printf("gb10smmu: enable failed (%d), SMMU left disabled, "
		    "CR0ACK %#x\n", error, rd4(R_CR0ACK));
		return (error);
	}
	return (0);
}

