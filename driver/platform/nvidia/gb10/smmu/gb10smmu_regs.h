/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_regs.h - the SMMUv3 registers, tables and queues the module programs
 */
#ifndef _GB10SMMU_REGS_H_
#define	_GB10SMMU_REGS_H_

#define	R_IDR0		0x000
#define	R_IDR1		0x004
#define	 IDR0_S2P	(1u << 0)	/* stage 2 translation present */
#define	 IDR0_COHACC	(1u << 4)
#define	 IDR1_TABLES_PRESET	(1u << 30)	/* tables already programmed */
#define	 IDR1_QUEUES_PRESET	(1u << 29)	/* queues already programmed */
#define	R_IDR5		0x014
#define	R_CR0		0x020
#define	 CR0_SMMUEN	(1u << 0)
#define	 CR0_EVENTQEN	(1u << 2)
#define	 CR0_CMDQEN	(1u << 3)
#define	R_CR0ACK	0x024
#define	R_CR1		0x028
/* CR1: shareability and cacheability of the tables (TABLE_*) and queues. */
#define	 CR1_SH_ISH		3u	/* inner shareable */
#define	 CR1_CACHE_WB		1u	/* write-back, read/write allocate */
#define	 CR1_TABLE_SH_SHIFT	10
#define	 CR1_TABLE_OC_SHIFT	8
#define	 CR1_TABLE_IC_SHIFT	6
#define	 CR1_QUEUE_SH_SHIFT	4
#define	 CR1_QUEUE_OC_SHIFT	2
#define	 CR1_QUEUE_IC_SHIFT	0
#define	R_CR2		0x02c
#define	 CR2_RECINVSID	(1u << 1)	/* invalid StreamID is recorded */
#define	 CR2_PTM	(1u << 2)	/* private TLB maintenance */
#define	R_GBPA		0x044
#define	R_IRQ_CTRL	0x050
#define	R_GERROR	0x060
#define	R_GERRORN	0x064
#define	R_STRTAB_BASE	0x080
#define	R_STRTAB_CFG	0x088
#define	R_CMDQ_BASE	0x090
#define	R_CMDQ_PROD	0x098
#define	R_CMDQ_CONS	0x09c
#define	R_EVENTQ_BASE	0x0a0
#define	R_EVENTQ_PROD	0x100a8
#define	R_EVENTQ_CONS	0x100ac
#define	MAPSIZE		0x20000

/* A PCI function number: bits 2:0 of a requester ID.  The functions of one
 * device sit next to each other in the requester and the stream ID spaces. */
#define	RID_FUNCTION_MASK	0x7u
#define	IDR1_SIDSIZE_MASK	0x3fu	/* IDR1.SIDSIZE, bits 5:0 */
#define	IDR0_ST_LVL_S		27	/* IDR0.ST_LVL, bits 28:27 */
#define	IDR0_ST_LVL_M		(0x3u << IDR0_ST_LVL_S)
#define	 IDR0_ST_LVL_2LEVEL	(0x1u << IDR0_ST_LVL_S)
#define	SID_BITS_MAX		32	/* IHI 0070 StreamID width */
#define	SID_TABLE_BITS_MAX	16	/* one PCI segment: 65536 entries */
#define	CMDQ_LOG2	5
#define	EVTQ_LOG2	10
#define	NSAVED		256

/* How many times a register is polled (1 us apart) before giving up. */
#define	POLL_TRIES	100000
/* How many events are printed as they arrive; the rest on demand. */
#define	EVENTS_PRINTED_MAX	48

/* gb10smmu.mode: what the SMMU does with the traffic of the GPU. */
#define	MODE_TRAP	1	/* stage 2 traps what the RMR regions do not map */
#define	MODE_IDENTITY	2	/* stage 2 maps everything one to one */

/* gb10smmu.eats (STE.EATS): what the SMMU does with ATS from the device. */
#define	EATS_ABORT	0	/* ATS translated requests are refused */
#define	EATS_FULL_ATS	1	/* full ATS */
#define	EATS_SPLIT	2	/* split-stage ATS */
#define	EATS_MAX	EATS_SPLIT

/* The size of the stage-2 output range the tables are allocated below. */
#define	SMMU_OAS_BITS	40

/* A queue index carries its wrap bit; the event queue's PROD also its overflow flag. */
#define	EVTQ_OVFLG	0x80000000u

/* Event record (IHI 0070, the event queue): 4 doublewords. */
#define	EVT_DWORDS	4
#define	EVT_BYTES	(EVT_DWORDS * sizeof(uint64_t))
#define	EVT_TYPE_MASK	0xffULL		/* dword 0, bits 7:0 */
#define	EVT_TYPE_ATS_TREQ	0x05	/* translation request over ATS */
#define	EVT_SID_SHIFT	32		/* dword 0, bits 63:32 */
#define	EVT1_RNW	(1ULL << 35)	/* the access was a read */
#define	EVT1_S2		(1ULL << 39)	/* the fault is in stage 2 */

/* Command queue: 2 doublewords an entry. */
#define	CMD_DWORDS	2
#define	CMD_CFGI_STE_RANGE	0x04
#define	 CMD_CFGI_RANGE_ALL	31	/* the range is every StreamID */
#define	CMD_TLBI_NSNH_ALL	0x30
#define	CMD_SYNC	0x46

/* Stream table entry: 8 doublewords. */
#define	STE_DWORDS	8
#define	STE0_V		1ULL
#define	STE0_CONFIG_SHIFT	1
#define	 STE_CONFIG_BYPASS	0x4ULL
#define	 STE_CONFIG_S2		0x6ULL	/* stage-2 translation, stage 1 bypass */
#define	STE1_SHCFG_INCOMING	(1ULL << 44)	/* shareability as the device sends it */
#define	STE1_EATS_SHIFT	28
#define	STE2_S2VMID	1ULL		/* the one VMID the module uses */
#define	STE2_S2T0SZ_SHIFT	32
#define	 STE2_S2T0SZ_512GIB	25	/* 64 - 25 = 39 bits: 512 GiB */
#define	STE2_S2SL0_L1	(1ULL << 38)	/* walk starts at level 1 */
#define	STE2_S2IR0_WB	(1ULL << 40)	/* inner write-back */
#define	STE2_S2OR0_WB	(1ULL << 42)	/* outer write-back */
#define	STE2_S2SH0_ISH	(3ULL << 44)	/* inner shareable */
#define	STE2_S2PS_40	(2ULL << 48)	/* 40-bit output */
#define	STE2_S2AA64	(1ULL << 51)	/* AArch64 stage-2 tables */
#define	STE2_S2R	(1ULL << 58)	/* record the faults */
#define	STE3_S2TTB_MASK	0x000ffffffffffff0ULL

/* STRTAB_BASE, CMDQ_BASE and EVENTQ_BASE: read-allocate hint. */
#define	BASE_RA		(1ULL << 62)

#define	GIB		(1ULL << 30)
#define	MIB2		(1ULL << 21)

/* Stage-2 descriptors, 4K granule. */
#define	S2_BLOCK	0x1ULL
#define	S2_TABLE	0x3ULL
#define	S2_AF		(1ULL << 10)
#define	S2_SH_IS	(3ULL << 8)
#define	S2_AP_RW	(3ULL << 6)
#define	S2_MEM_WB	(0xfULL << 2)	/* Normal, write-back */
#define	S2_MEM_DEV	(0x1ULL << 2)	/* Device-nGnRE */
#define	S2_XN		(1ULL << 54)

/* The stage-2 table covers 512 GiB; one L1 entry per GiB. */
#define	L1_ENTRIES	512

/* The first GiB entries of the address space are MMIO. */
#define	MMIO_GIB	2

#endif /* !_GB10SMMU_REGS_H_ */
