/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake.h - test controls of the fake backend (not installed).
 */
#ifndef _NVRM_FAKE_H_
#define _NVRM_FAKE_H_

#include <stdint.h>

#include <nvrm/nvrm_monitor.h>

void	nvrm_fake_inject(int prop, int reason);
void	nvrm_fake_inject_value(int prop, uint64_t value);
void	nvrm_fake_inject_tpc_fail(int gpc);
void	nvrm_fake_inject_uuid_fail(int reason);
void	nvrm_fake_inject_str_fail(int prop, int reason);
void	nvrm_fake_inject_classes(const uint32_t *list, unsigned n);
void	nvrm_fake_inject_classes_fail(int reason);
void	nvrm_fake_inject_zcull_fail(int reason);
void	nvrm_fake_inject_atom_size(uint64_t bytes, int reason);
int	nvrm_fake_inject_va_granule(uint64_t granule);
void	nvrm_fake_inject_clear(void);
int	nvrm_fake_fd(void);
/* The names of the fake GPUs NVRM_FAKE_PROFILE accepts, in table order. */
unsigned nvrm_fake_profile_count(void);
const char *nvrm_fake_profile_name(unsigned i);

/*
 * The monitor of the fake backend: the values a profile reports, and what a
 * profile has no control for.  The fake stands in for the RM provider, so
 * its values are reported as coming from the RM.
 */
#define NVRM_FAKE_MON_NO_SAMPLE	0x1	/* no utilization sample yet */
#define NVRM_FAKE_MON_NO_CLOCKS	0x2	/* no control for the clocks */
#define NVRM_FAKE_MON_NO_POWER	0x4	/* no control for the power */
#define NVRM_FAKE_MON_NO_TEMP	0x8	/* no control for the temperature */

typedef struct nvrm_fake_process {
	int32_t		pid;
	uint32_t	engine;		/* enum nvrm_engine */
	uint64_t	utilization;	/* percent */
	const char	*name;
} nvrm_fake_process;

typedef struct nvrm_fake_monitor {
	unsigned	flags;		/* NVRM_FAKE_MON_* */
	uint64_t	util[NVRM_ENGINE__COUNT];
	uint64_t	memory_total, memory_used, memory_free;
	uint64_t	clock_sm, clock_memory, clock_video;
	uint64_t	power_draw, power_limit;
	uint64_t	temperature_gpu, temperature_memory;
	uint64_t	ecc_corrected, ecc_uncorrected;
	uint64_t	xid_last, xid_count;
	uint64_t	pstate;
	unsigned	nprocs;
	nvrm_fake_process procs[4];
} nvrm_fake_monitor;

/* The flags every profile reports with (the tests set them). */
void	nvrm_fake_inject_monitor(unsigned flags);
/* The engine the fake reports its processes on (NVRM_ENGINE__COUNT: the
 * engine of the profile).  An engine out of range is what a provider that
 * does not know the engine would report. */
void	nvrm_fake_inject_process_engine(uint32_t engine);

/*
 * The memory model (nvrm_fake_mem.c).  A software GPU: video and system memory
 * are regions of one anonymous shared object per GPU, the VA space is a table
 * of reservations and mappings, and nvrm_fake_gpu_access() reads or writes
 * through it as the GPU would.  The fake keeps process-wide state: use one
 * thread.
 */
enum {
	NVRM_FAKE_OP_CLIENT_OPEN = 1, NVRM_FAKE_OP_DESC, NVRM_FAKE_OP_VA_RESERVE,
	NVRM_FAKE_OP_ALLOC, NVRM_FAKE_OP_REGISTER, NVRM_FAKE_OP_MAP_GPU,
	NVRM_FAKE_OP_MAP_CPU, NVRM_FAKE_OP_EXPORT, NVRM_FAKE_OP_IMPORT,
	NVRM_FAKE_OP_LIMIT, NVRM_FAKE_OP_APERTURE_SIZE, NVRM_FAKE_OP_WRITE,
	NVRM_FAKE_OP_RIGHTS, NVRM_FAKE_OP_DESC_SIZE,
	/* releases the "RM" refuses: what they hold stays until client close */
	NVRM_FAKE_OP_VA_RELEASE, NVRM_FAKE_OP_FREE, NVRM_FAKE_OP_UNMAP_GPU,
	NVRM_FAKE_OP_UNMAP_CPU, NVRM_FAKE_OP_OVERMAP_CPU,
	/* the overmap replaces the range and then fails: the range is not
	 * the object's any more, but the call did not succeed */
	NVRM_FAKE_OP_OVERMAP_CPU_REFUSED,
	NVRM_FAKE_OP__COUNT
};

typedef struct nvrm_fake_mem_stats {
	unsigned	clients, objects, reservations, gpu_maps;
	uint64_t	vram_free, sys_free;	/* bytes not allocated */
	unsigned	vram_extents, sys_extents;
	uint64_t	traps, checked;		/* Device accesses refused / checked */
} nvrm_fake_mem_stats;

/* Fail the nth next call of an operation with NVRM_E_RM (nth 0 disarms
 * it; an op out of range is ignored); _clear disarms every one. */
void	nvrm_fake_mem_fail(int op, unsigned nth);
void	nvrm_fake_mem_fail_clear(void);
/* The host page size the fake aligns objects to (0: sysconf's). */
void	nvrm_fake_mem_host_page(uint64_t bytes);
/* The address the fake places the next VA reservation at (0: the address
 * the core picked): the RM places the VA inside the VA space, so the core
 * has to take the address it is given. */
void	nvrm_fake_mem_va_place(uint64_t addr);
void	nvrm_fake_mem_va_place_fixed(uint64_t addr);
void	nvrm_fake_mem_stats_get(nvrm_fake_mem_stats *st);

/*
 * The UVM device of the fake backend (nvrm_fake_uvm.c): a software
 * /dev/nvidia-uvm that checks the order of the calls (initialize before
 * anything, a GPU before its VA space, a VA space before its channels) and
 * keeps the CPU side real: a managed range is an anonymous mapping made at the
 * address asked for without replacing another mapping.  Process-wide state:
 * use one thread.
 */
enum {
	NVRM_FAKE_UVM_OP_GPU_UUID = 1, NVRM_FAKE_UVM_OP_NODE_OPEN,
	NVRM_FAKE_UVM_OP_INITIALIZE, NVRM_FAKE_UVM_OP_MM_BIND,
	NVRM_FAKE_UVM_OP_GPU_REGISTER, NVRM_FAKE_UVM_OP_VASPACE_REGISTER,
	NVRM_FAKE_UVM_OP_CHAN_REGISTER, NVRM_FAKE_UVM_OP_RANGE_MAP,
	NVRM_FAKE_UVM_OP_RANGE_UNMAP, NVRM_FAKE_UVM_OP_CHAN_UNREGISTER,
	NVRM_FAKE_UVM_OP_VASPACE_UNREGISTER, NVRM_FAKE_UVM_OP_GPU_UNREGISTER,
	NVRM_FAKE_UVM_OP_MM_UNBIND, NVRM_FAKE_UVM_OP_NODE_CLOSE,
	NVRM_FAKE_UVM_OP__COUNT
};

/* How an injected failure shows: the system call failed (NVRM_E_IO), the
 * module answered with an rmStatus (NVRM_E_RM), the address is in use
 * (NVRM_E_BUSY) or the module was busy (NVRM_E_AGAIN). */
enum { NVRM_FAKE_UVM_FAIL_SYSCALL = 1, NVRM_FAKE_UVM_FAIL_STATUS,
    NVRM_FAKE_UVM_FAIL_BUSY, NVRM_FAKE_UVM_FAIL_AGAIN };
/* ORed into how: the call keeps failing from the nth one on. */
#define NVRM_FAKE_UVM_FAIL_STICKY	0x100
#define NVRM_FAKE_UVM_FAIL_KIND_MASK	0xff

/* What the page-directory handover does to the client's own objects. */
enum { NVRM_FAKE_UVM_HANDOVER_CLEAN = 0, NVRM_FAKE_UVM_HANDOVER_CLOBBER,
    NVRM_FAKE_UVM_HANDOVER_KILL_CHANNEL };

typedef struct nvrm_fake_uvm_stats {
	unsigned	nodes, bound, gpus, vaspaces, chans, maps;
	/* what a closed node still held: the library left it registered */
	unsigned	leaked;
	/* the flags of the last UVM_INITIALIZE the node accepted */
	uint64_t	init_flags;
} nvrm_fake_uvm_stats;

/* Test seam: called at the start of every call of the fake module, with the
 * operation (NULL disarms it; _reset does). */
extern void (*nvrm_fake_uvm_hook)(int op);
/* Fail the nth next call of an operation (nth 0 disarms it). */
void	nvrm_fake_uvm_fail(int op, unsigned nth, int how);
void	nvrm_fake_uvm_node_missing(int on);
void	nvrm_fake_uvm_handover(int mode);
/* Every mapping lands this many bytes above the address asked for, until
 * this is called with 0 (or the controls are reset). */
void	nvrm_fake_uvm_map_skew(uint64_t delta);
/* The calls made, oldest first: the operation, negated when it failed.
 * Returns the number written; _log_clear forgets them. */
unsigned nvrm_fake_uvm_log(int *ops, unsigned max);
void	nvrm_fake_uvm_log_clear(void);
void	nvrm_fake_uvm_stats_get(nvrm_fake_uvm_stats *st);
/* Disarm every control and forget the log (the counters stay: a test
 * checks them for leaks). */
void	nvrm_fake_uvm_reset(void);

/*
 * The fake channel engine (nvrm_fake_chan.c): the class numbers it reports,
 * the copy-engine methods it executes (offsets in bytes) and the launch bits
 * it understands.  Tests build pushbuffers from these names.
 */
#define NVRM_FAKE_CLASS_3D		0xce97
#define NVRM_FAKE_CLASS_COMPUTE		0xcec0
#define NVRM_FAKE_CLASS_I2M		0xcd40
#define NVRM_FAKE_CLASS_2D		0x902d
#define NVRM_FAKE_CLASS_COPY		0xcab5
#define NVRM_FAKE_CLASS_GPFIFO		0xca6f

/* The subchannel each engine's class is bound to (compute is NVRM_SUBCH_COMPUTE). */
#define NVRM_FAKE_SUBCH_I2M		2
#define NVRM_FAKE_SUBCH_2D		3
#define NVRM_FAKE_SUBCH_COPY		4

/* Methods below this offset (in bytes) are the host's, not the engine's. */
#define NVRM_FAKE_HOST_METHOD_LIMIT	0x100
/* The semaphore address is 4-byte aligned: its low two bits are not address. */
#define NVRM_FAKE_SEM_ADDR_LOW_MASK	0xfffffffcU
/* The doorbell that an injected stall swallows: the second one rung. */
#define NVRM_FAKE_STALL_DOORBELL	2

#define NVRM_FAKE_COPY_OFFSET_IN_UPPER	0x400
#define NVRM_FAKE_COPY_OFFSET_IN_LOWER	0x404
#define NVRM_FAKE_COPY_OFFSET_OUT_UPPER	0x408
#define NVRM_FAKE_COPY_OFFSET_OUT_LOWER	0x40c
#define NVRM_FAKE_COPY_PITCH_IN		0x410
#define NVRM_FAKE_COPY_PITCH_OUT	0x414
#define NVRM_FAKE_COPY_LINE_LENGTH_IN	0x418
#define NVRM_FAKE_COPY_LINE_COUNT	0x41c
#define NVRM_FAKE_COPY_LAUNCH_DMA	0x300
/* The remap (class header of the copy engine, SET_REMAP_*): two constants
 * and a word that says, for each destination component, where it comes from. */
#define NVRM_FAKE_COPY_REMAP_CONST_A	0x700
#define NVRM_FAKE_COPY_REMAP_CONST_B	0x704
#define NVRM_FAKE_COPY_REMAP_COMPONENTS	0x708
#define NVRM_FAKE_REMAP_DST_SHIFT(i)	((i) * 4)	/* 3 bits for each of x y z w */
#define NVRM_FAKE_REMAP_DST_MASK	0x7U
#define NVRM_FAKE_REMAP_SRC_X		0U		/* SRC_X .. SRC_W are 0..3 */
#define NVRM_FAKE_REMAP_CONST_A		4U
#define NVRM_FAKE_REMAP_CONST_B		5U
#define NVRM_FAKE_REMAP_NO_WRITE	6U
#define NVRM_FAKE_REMAP_SIZE_SHIFT	16	/* component size - 1 */
#define NVRM_FAKE_REMAP_SRC_SHIFT	20	/* source components - 1 */
#define NVRM_FAKE_REMAP_DSTN_SHIFT	24	/* destination components - 1 */
#define NVRM_FAKE_REMAP_FIELD_MASK	0x3U
#define NVRM_FAKE_REMAP_COMPONENTS_MAX	4
#define NVRM_FAKE_COPY_SET_SEMAPHORE_A	0x240
#define NVRM_FAKE_COPY_SET_SEMAPHORE_B	0x244
#define NVRM_FAKE_COPY_SET_SEMAPHORE_PAYLOAD 0x248
/* SEMAPHORE_TYPE of the launch word (bits 4:3): none, one word released after the copy */
#define NVRM_FAKE_COPY_SEM_SHIFT	3
#define NVRM_FAKE_COPY_SEM_MASK		(0x3U << NVRM_FAKE_COPY_SEM_SHIFT)
#define NVRM_FAKE_COPY_SEM_ONE_WORD	1U
#define NVRM_FAKE_COPY_SEM_ADDR_UPPER_MASK 0xffU

/* The data transfer type is the low two bits of the launch word. */
#define NVRM_FAKE_COPY_TYPE_MASK	0x3U
#define NVRM_FAKE_COPY_TYPE_NONE	0U
#define NVRM_FAKE_COPY_TYPE_PIPELINED	1U
#define NVRM_FAKE_COPY_TYPE_INVALID	3U
#define NVRM_FAKE_COPY_LAUNCH_SEMAPHORE	(0x3U << 3)
#define NVRM_FAKE_COPY_LAUNCH_SRC_PITCH	(1U << 7)
#define NVRM_FAKE_COPY_LAUNCH_DST_PITCH	(1U << 8)
#define NVRM_FAKE_COPY_LAUNCH_MULTI_LINE (1U << 9)
#define NVRM_FAKE_COPY_LAUNCH_REMAP	(1U << 10)
#define NVRM_FAKE_COPY_LAUNCH_SRC_PHYSICAL (1U << 12)
#define NVRM_FAKE_COPY_LAUNCH_DST_PHYSICAL (1U << 13)
#define NVRM_FAKE_COPY_LAUNCH_SCRUB	(1U << 23)
#endif
