/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu: minimal bring-up of the SMMUv3 in front of the GB10 GPU.
 * FreeBSD leaves this SMMU disabled (global bypass); Linux enables it.
 * This module programs it by hand, without interrupts:
 *
 *   - linear stream table sized for the stream IDs the IORT maps; every STE
 *     is BYPASS except the stream ID the IORT gives for the GPU, which uses
 *     stage-2 translation;
 *   - gb10smmu.mode=1 "trap": the stage-2 table maps only the RMR regions
 *     the IORT reserves for the GPU (gb10smmu.rmr=0 leaves even those out);
 *     every other access is terminated and recorded in the event queue;
 *   - gb10smmu.mode=2 "ident": the stage-2 table identity-maps 0-512 GiB
 *     with 1 GiB blocks.
 *
 * Every fact the module programs comes from the device, not from a
 * constant: the SMMU base address, the stream IDs and the RMR regions are
 * read from the ACPI IORT table (AcpiGetTable("IORT", ...)), which is
 * where the firmware says where the SMMU is, which PCI requester IDs map
 * to which stream IDs and which memory ranges are reserved for the GPU.
 * The IORT is read by gb10smmu_iort.c, which bounds every read against the
 * table and against the node it belongs to, and which fails on anything it
 * cannot make sense of.  There is no best effort in it: a table that does
 * not add up means the module does not attach.
 *
 * The addresses the first version of this module hardcoded are kept only
 * as a cross-check: when the IORT says something else, the module says so
 * and programs what the IORT says.  A hardcoded address belongs to one
 * board; the IORT belongs to the machine the module runs on.
 *
 * When the IORT has no SMMUv3 node for the GPU, the module refuses to
 * attach and says why: there is nothing to program, and another board's
 * constants are not a substitute for the machine's own description.
 *
 * The module must be loaded before the nvidia(4) driver: the GPU
 * translates its addresses while its firmware starts, which is before the
 * driver opens the device.  The module refuses to attach while the nvidia
 * driver is attached to a device, and refuses to unload while it is.
 *
 * The event queue is polled from a callout.  sysctl debug.gb10smmu.dump=1
 * prints the state and the saved events.  Unloading disables the SMMU again
 * (back to global bypass).
 *
 * Tunables (kenv, before kldload): gb10smmu.mode (required, 1 or 2),
 * gb10smmu.rmr (map the RMR regions in mode 1), gb10smmu.eats (STE.EATS of
 * the stage-2 SIDs: 0 refuse ATS translation requests, 1 full ATS (default);
 * BOOT 106 showed that the GPU's FWSEC sends ATS translation requests for
 * the GSP-FMC image), gb10smmu.seg and gb10smmu.rid (the PCI segment and
 * requester ID of the GPU, which say which node of the IORT is the GPU's;
 * they default to the ones the GPU has in the device tree of the running
 * machine, which is where a single-segment machine has them).
 *
 * Register and structure layouts follow the Arm SMMUv3 specification
 * (IHI 0070); names as in sys/arm64/iommu/smmureg.h.
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

/* The state of the module, and the type its memory is accounted to. */
struct gb10smmu_softc sc;
MALLOC_DEFINE(M_GB10SMMU, "gb10smmu", "gb10smmu tables");

/*
 * gb10smmu_start_held - the attach, with the holds taken.
 *
 * The nvidia driver is checked for and the SMMU is changed under the same
 * holds, so nothing comes in between them.
 */
static int
gb10smmu_start_held(void)
{
	int error;

	/*
	 * The GPU has to be in the machine before anything else: the module
	 * programs the SMMU of that GPU and of no other device.  A machine
	 * without it has no SMMU of ours to program, and the module says so
	 * instead of programming one that belongs to something else.
	 *
	 * The walk of the device tree happens under the holds: the tree may
	 * change under the walk (device_get_children() takes the bus
	 * topology lock, and a device that attaches while it is read
	 * changes it), and the GPU the walk finds and the facts taken from
	 * it must not change after it.
	 */
	if (!gb10smmu_find_gpu(root_bus)) {
		printf("gb10smmu: refusing to attach: this machine has no "
		    "NVIDIA GB10 GPU (PCI %04x:%04x); the module programs the "
		    "SMMU in front of that GPU and nothing else: remove "
		    "gb10smmu_load from loader.conf on this machine "
		    "(make configure adds it only where the GPU is)\n",
		    GB10SMMU_PCI_VENDOR, GB10SMMU_PCI_DEVICE);
		return (ENXIO);
	}
	printf("gb10smmu: GPU %s: PCI %04x:%04x segment %u requester ID "
	    "%#x\n", sc.gpu_name, sc.gpu_vendor, sc.gpu_device, sc.gpu_seg,
	    sc.gpu_rid);

	/*
	 * The enable path, one step at a time.  Every step that fails stops
	 * the enable: the module does not load and the SMMU stays off.
	 */
	error = gb10smmu_before_nvidia();
	if (error != 0)
		return (error);
	error = gb10smmu_facts();
	if (error != 0)
		return (error);
	error = gb10smmu_check_facts();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_FACTS);
		return (error);
	}
	error = gb10smmu_alloc_l2();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_FACTS);
		return (error);
	}
	error = gb10smmu_map_regs();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_L2);
		return (error);
	}
	printf("gb10smmu: base %#lx IDR0 %08x IDR1 %08x IDR5 %08x CR0 %08x "
	    "GBPA %08x\n", sc.base, rd4(R_IDR0), rd4(R_IDR1), rd4(R_IDR5),
	    rd4(R_CR0), rd4(R_GBPA));
	error = gb10smmu_check_fresh();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_REGS);
		return (error);
	}
	error = gb10smmu_check_coherent();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_REGS);
		return (error);
	}

	error = gb10smmu_alloc_tables();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_TABLES);
		return (error);
	}
	error = gb10smmu_stage2();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_TABLES);
		return (error);
	}
	gb10smmu_fill_strtab();

	gb10smmu_program();
	error = gb10smmu_enable();
	if (error != 0) {
		gb10smmu_unwind(UNWIND_TABLES);
		return (error);
	}
	sc.enabled = 1;
	callout_init(&sc.co, 1);
	callout_reset(&sc.co, 1, evtq_poll, NULL);
	printf("gb10smmu: enabled, mode %s%s, GPU stream %#x "
	    "translated, the other %u entries bypass; strtab %#jx l1 %#jx "
	    "evtq %#jx\n",
	    sc.mode == MODE_TRAP ? "trap" : "identity",
	    sc.mode == MODE_TRAP ? (sc.rmr ? " (RMR regions mapped)" : " (nothing "
	    "mapped)") : "", sc.gpu_sid, (1u << sc.strtab_log2) - 1,
	    (uintmax_t)vtophys(sc.strtab), (uintmax_t)vtophys(sc.l1),
	    (uintmax_t)vtophys(sc.evtq));
	dump_state();
	return (0);
}

static int
gb10smmu_start(void)
{
	int error;

	mtx_init(&sc_lock, "gb10smmu", "gb10smmu", 0);
	error = gb10smmu_tunables();
	if (error != 0) {
		mtx_destroy(&sc_lock);
		return (error);
	}

	/*
	 * The holds are taken: the check for the nvidia driver and the
	 * change of the SMMU are one thing, and a device that comes in
	 * between them waits for the module.
	 */
	gb10smmu_hold();
	error = gb10smmu_start_held();
	gb10smmu_unhold();
	if (error != 0)
		mtx_destroy(&sc_lock);
	return (error);
}

/*
 * gb10smmu_stop_held - the unload, with the holds taken.
 */
static int
gb10smmu_stop_held(void)
{
	/*
	 * Unloading puts the SMMU back into global bypass.  A GPU that runs
	 * with a translation table it can no longer answer faults, so the
	 * module refuses to unload while the nvidia driver is attached.
	 */
	if (nvidia_attached()) {
		printf("gb10smmu: refusing to unload: the nvidia driver is "
		    "still attached to the GPU; unload the driver first "
		    "(kldunload nvidia)\n");
		return (EBUSY);
	}
	if (sc.enabled) {
		sc.enabled = 0;
		callout_drain(&sc.co);
		evtq_poll(NULL);
		dump_state();
		/* SMMUEN off first: streams return to global bypass. */
		if (cr0_set(CR0_CMDQEN | CR0_EVENTQEN) != 0 ||
		    cr0_set(0) != 0) {
			printf("gb10smmu: could not disable the SMMU; refusing "
			    "to unload: the module stays loaded and the SMMU "
			    "stays as it is\n");
			sc.enabled = 1;
			callout_reset(&sc.co, 1, evtq_poll, NULL);
			return (EBUSY);
		}
		wr8(R_STRTAB_BASE, 0);
		wr4(R_STRTAB_CFG, 0);
		wr8(R_CMDQ_BASE, 0);
		wr8(R_EVENTQ_BASE, 0);
		wr4(R_CR1, 0);
		wr4(R_CR2, 0);
		free_tables();
	}
	pmap_unmapdev(sc.va, MAPSIZE);
	sc.va = NULL;
	free(sc.rmrs, M_GB10SMMU);
	sc.rmrs = NULL;
	sc.nrmrs = 0;
	return (0);
}

static int
gb10smmu_stop(void)
{
	int error;

	if (sc.va == NULL)
		return (0);
	/* The check for the nvidia driver and the change of the SMMU are
	 * one thing, under the same holds as the load path. */
	gb10smmu_hold();
	error = gb10smmu_stop_held();
	gb10smmu_unhold();
	/*
	 * A refused unload keeps the module loaded: the kernel does not
	 * unload a module whose unload handler returns an error.  The lock
	 * the module holds is then still in use, and the next unload
	 * attempt takes it again, so it must not be destroyed here.  Only
	 * an unload that was not refused really takes the module away.
	 */
	if (error != 0)
		return (error);
	mtx_destroy(&sc_lock);
	return (0);
}

static int
gb10smmu_modevent(module_t mod, int type, void *data)
{
	switch (type) {
	case MOD_LOAD:
		return (gb10smmu_start());
	case MOD_UNLOAD:
		return (gb10smmu_stop());
	default:
		return (EOPNOTSUPP);
	}
}

static moduledata_t gb10smmu_mod = { "gb10smmu", gb10smmu_modevent, NULL };
DECLARE_MODULE(gb10smmu, gb10smmu_mod, SI_SUB_DRIVERS, SI_ORDER_ANY);
MODULE_VERSION(gb10smmu, 1);
