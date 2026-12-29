/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_priv.h - the state of the module and what its files share
 */
#ifndef _GB10SMMU_PRIV_H_
#define	_GB10SMMU_PRIV_H_

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/module.h>
#include <sys/malloc.h>
#include <sys/callout.h>
#include <sys/sysctl.h>
#include <sys/bus.h>
#include <sys/mutex.h>
#include <vm/vm.h>
#include <vm/pmap.h>
#include <machine/atomic.h>
#include <machine/vmparam.h>
#include <contrib/dev/acpica/include/acpi.h>

#include "gb10smmu_iort.h"
#include "gb10smmu_gpu.h"
#include "gb10smmu_regs.h"

MALLOC_DECLARE(M_GB10SMMU);

extern struct mtx sc_lock;

/*
 * The GPU the module programs the SMMU of is an NVIDIA GB10 (GB20B): the
 * module finds that device in the device tree of the running machine
 * before it touches anything, and the SMMU it programs is the one the
 * machine says stands in front of that GPU.  The identity of the device
 * and the rules about it are in gb10smmu_gpu.h.
 */
struct gb10smmu_softc {
	char		*va;
	u_long		base;
	int		mode, rmr, eats, enabled;
	uint64_t	*strtab, *cmdq, *evtq, *l1, **l2;
	uint32_t	cmd_prod;
	struct callout	co;
	uint64_t	nevents, noverflow;
	u_int		nsaved, nprinted;
	uint64_t	saved[NSAVED][4];
	sbintime_t	saved_t[NSAVED];

	/* What the IORT says. */
	uint64_t	iort_base;		/* the SMMUv3 base address */
	uint32_t	iort_model;
	uint32_t	iort_flags;
	uint32_t	iort_node;		/* the SMMUv3 node */
	uint32_t	iort_holder;		/* the node that holds them */
	uint32_t	iort_holder_type;	/* and what kind of node */
	uint32_t	iort_rid_lo;		/* the requester IDs of it */
	uint32_t	iort_rid_hi;
	uint32_t	gpu_sid;		/* translated requester */
	u_int		strtab_log2;		/* STRTAB_BASE_CFG.LOG2SIZE */
	int		nsid;			/* the stream-ID ranges */
	struct gb10smmu_sidrange sid[GB10SMMU_MAX_SIDRANGE];
	struct gb10smmu_rmr	*rmrs;		/* the memory reserved for it */
	int		nrmrs;

	/* The GPU in the machine, found in the device tree. */
	device_t	gpu_dev;		/* the GPU itself */
	uint32_t	gpu_vendor;		/* its PCI vendor ID */
	uint32_t	gpu_device;		/* its PCI device ID */
	uint32_t	gpu_seg;		/* its PCI segment number */
	uint32_t	gpu_rid;		/* its PCI requester ID */
	char		gpu_name[64];		/* its name in the device tree */
};
extern struct gb10smmu_softc sc;


/*
 * The rungs of the unwind: how far the load path got before it gave up.
 * One ladder and one function, so a rung cannot be picked wrongly: the
 * load path names the rung it reached and gb10smmu_unwind() gives back
 * everything up to it.
 */
#define	UNWIND_FACTS	1	/* the memory regions the IORT gave */
#define	UNWIND_L2	2	/* the level-2 table's index */
#define	UNWIND_REGS	3	/* the SMMU's register window */
#define	UNWIND_TABLES	4	/* the stream table and the queues */


static __inline uint32_t
rd4(u_int off)
{
	return (*(volatile uint32_t *)(sc.va + off));
}

static __inline void
wr4(u_int off, uint32_t v)
{
	*(volatile uint32_t *)(sc.va + off) = v;
}

static __inline void
wr8(u_int off, uint64_t v)
{
	*(volatile uint64_t *)(sc.va + off) = v;
}

int nvidia_attached(void);
int gb10smmu_find_gpu(device_t dev);
void gb10smmu_hold(void);
void gb10smmu_unhold(void);
int read_iort(void);
int cr0_set(uint32_t v);
void cmd_put(uint64_t w0, uint64_t w1);
int cmd_flush(void);
void evtq_poll(void *arg);
void dump_state(void);
void *alloc_tbl(size_t size);
int build_s2(void);
int sid_is_gpu(u_long sid);
void free_tables(void);
void free_rmrs(void);
int gb10smmu_tunables(void);
int gb10smmu_before_nvidia(void);
int gb10smmu_facts(void);
int gb10smmu_check_facts(void);
void gb10smmu_unwind(int rung);
int gb10smmu_alloc_l2(void);
int gb10smmu_map_regs(void);
int gb10smmu_check_fresh(void);
int gb10smmu_check_coherent(void);
int gb10smmu_alloc_tables(void);
int gb10smmu_stage2(void);
void gb10smmu_fill_strtab(void);
void gb10smmu_program(void);
int gb10smmu_enable(void);

#endif /* !_GB10SMMU_PRIV_H_ */
