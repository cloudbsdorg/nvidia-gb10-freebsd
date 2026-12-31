/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute.h - compute launches on a GPFIFO channel.
 */
#ifndef _NVRM_NVRM_COMPUTE_H_
#define _NVRM_NVRM_COMPUTE_H_

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute_abi.h>

__BEGIN_DECLS

/* One compute queue of a client: the channel, the compute engine object and
 * the memory the launches are written in. */
typedef struct nvrm_compute nvrm_compute;
/* One kernel the queue can launch: its code placed in GPU memory. */
typedef struct nvrm_compute_kernel nvrm_compute_kernel;

/*
 * The subchannel the compute engine is bound to.  The numbers are the RM's
 * own order (the 3D engine is on 0, compute on 1, inline-to-memory on 2, 2D
 * on 3 and copy on 4), and nvrm_chan_info.subch_class[] tells which class
 * the channel has on each.
 */
#define NVRM_SUBCH_COMPUTE	1

#define NVRM_COMPUTE_MAX_CBUFS	8	/* constant buffers of a launch */
#define NVRM_COMPUTE_SLOTS	8	/* launches in flight at most */

/* What the launch needs of an address and of the sizes, from the QMD. */
#define NVRM_COMPUTE_CODE_ALIGN	128	/* the program address */
#define NVRM_COMPUTE_CBUF_ALIGN	64	/* a constant buffer's address */
#define NVRM_COMPUTE_CBUF_UNIT	16	/* its size is a multiple of this */
#define NVRM_COMPUTE_CBUF_MAX	65536	/* and at most this */
#define NVRM_COMPUTE_MAX_THREADS	1024	/* per block */
#define NVRM_COMPUTE_MAX_SMEM	(99 * 1024)	/* shared memory per block */
/* The local memory of a thread: at most 512 KiB (the CUDA C++ Programming
 * Guide, Technical Specifications per Compute Capability: "Maximum amount of
 * local memory per thread").  The fields of the QMD hold more. */
#define NVRM_COMPUTE_MAX_LMEM	(512U * 1024)

/* The local and shared windows for the 4 GiB shared-window layout.
 * With 16 MiB shared windows the excluded interval is [0xfe000000, 4 GiB).
 * The launch checks code and constant buffers against its class's interval. */
#define NVRM_WINDOW_BEGIN	0xff000000ULL
#define NVRM_WINDOW_END		(2ULL << 32)

#define NVRM_COMPUTE_PARAM_MAX	4096	/* the parameter buffer of a kernel */
#define NVRM_COMPUTE_CODE_MAX	(1U << 20)	/* the code of a kernel */
#define NVRM_COMPUTE_CODE_PAD	4096U	/* zero bytes after the code: the
					 * fetch reads ahead; the constant data
					 * of a kernel follows them */

/* One constant buffer of a launch: the kernel reads it as c[index][...]. */
typedef struct nvrm_compute_cbuf {
	uint32_t	index;		/* 0 .. NVRM_COMPUTE_MAX_CBUFS - 1 */
	uint32_t	size;		/* bytes, a multiple of 16, 16 .. 65536 */
	uint64_t	va;		/* GPU address, a multiple of 64 */
} nvrm_compute_cbuf;

/*
 * The whole description of one launch, for the low-level calls
 * (nvrm_compute_launch_desc and nvrm_compute_qmd_build): where the program
 * is, what the compiler said it needs, the shape of the grid and the
 * constant buffers it reads.  num_gprs, barriers and smem_bytes are the
 * values of the compiler's own shader info (NAK's nak_shader_info).
 * lmem_bytes is the shader's local memory per thread (the stack, the private
 * arrays, the spills): the queue sets up its local memory area for it, one
 * area for the queue sized by the most any launch of it has asked, from the
 * device's own warps, SMs and TPCs, and grown (after the queue has run what it
 * was given) when a kernel needs more.  More than NVRM_COMPUTE_MAX_LMEM is
 * refused (NVRM_E_RANGE), and so is a device that reports no TPC count or an
 * area the device's memory cannot hold (NVRM_E_NOMEM).
 */
typedef struct nvrm_compute_desc {
	uint32_t	size;		/* sizeof(nvrm_compute_desc); 0 means that */
	uint32_t	flags;		/* none yet: must be 0 */
	uint64_t	code_va;	/* the program, a multiple of 128 */
	uint32_t	num_gprs;	/* registers per thread, 1 .. 255 */
	uint32_t	barriers;	/* control barriers, 0 .. 16 */
	uint32_t	smem_bytes;	/* shared memory per block, at most 99 KiB */
	uint32_t	lmem_bytes;	/* per thread, at most NVRM_COMPUTE_MAX_LMEM */
	uint32_t	block[3];	/* threads: x, y at most 1024, z at most 64,
					   at most 1024 in all, none 0 */
	uint32_t	grid[3];	/* blocks: x, y and z (y and z at most
					   65535), none 0 */
	/* The most warps and the most blocks one multiprocessor holds, from
	 * nvrm_device_info (max_warps_per_mp, max_blocks_per_mp): the QMD
	 * names the shared memory configuration for as many blocks as fit.
	 * 0 means the limits of the class's row (the queue's own launches
	 * use the device's).  At most 64 warps and 32 blocks. */
	uint32_t	max_warps_per_mp;
	uint32_t	max_blocks_per_mp;
	uint32_t	ncbufs;		/* 0 .. NVRM_COMPUTE_MAX_CBUFS */
	nvrm_compute_cbuf cbufs[NVRM_COMPUTE_MAX_CBUFS];
} nvrm_compute_desc;

/* One kernel: its code, as the compiler made it, and what it needs. */
typedef struct nvrm_compute_kernel_params {
	uint32_t size;		/* sizeof(nvrm_compute_kernel_params); 0 means that */
	uint32_t reserved;	/* zero */
	const char *name;
	const void *code;	/* the code the compiler made */
	size_t code_bytes;
	uint32_t gprs;		/* registers per thread */
	uint32_t shared_bytes;	/* static shared memory */
	uint32_t local_bytes;	/* per-thread local memory, at most
				 * NVRM_COMPUTE_MAX_LMEM */
	uint32_t param_bytes;	/* the size of the parameter buffer */
	const void *const_data;	/* the constant data of the module, or NULL:
				 * constant buffer 1 of every launch of the
				 * kernel (nvrm_compute_abi.h); at most
				 * NVRM_COMPUTE_CBUF_MAX bytes */
	size_t const_bytes;
} nvrm_compute_kernel_params;

typedef struct nvrm_compute_launch_params {
	uint32_t size;		/* sizeof(nvrm_compute_launch_params), or
				 * NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE, the
				 * structure before stack_bytes; 0 means the
				 * older one (it has no stack_bytes) */
	uint32_t grid[3];
	uint32_t block[3];
	uint32_t shared_bytes;	/* dynamic shared memory */
	const void *params;	/* param_bytes bytes, laid out as the PTX
				 * .param list says; libnvrm copies them into
				 * the constant buffer of the launch */
	size_t param_bytes;
	uint64_t module_data_va; /* the device address of the module data
				  * region, 0 when the module has none: the
				  * library writes it at NVRM_CB0_MODDATA of
				  * constant buffer 0 */
	/* Local memory of each thread beyond the kernel's own (the stack
	 * the caller asked for): added to the kernel's local_bytes, and the
	 * sum is at most NVRM_COMPUTE_MAX_LMEM (NVRM_E_RANGE above).  An
	 * older size of this structure (NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE)
	 * has none. */
	uint32_t stack_bytes;
	uint32_t reserved;	/* zero */
} nvrm_compute_launch_params;
/* sizeof(nvrm_compute_launch_params) before stack_bytes. */
#define NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE	\
	offsetof(nvrm_compute_launch_params, stack_bytes)

typedef struct nvrm_compute_info {
	uint32_t	size;		/* sizeof(nvrm_compute_info); 0 means that */
	uint32_t	cls_compute;	/* the class bound to the subchannel */
	uint32_t	subch;		/* the subchannel (NVRM_SUBCH_COMPUTE) */
	uint32_t	qmd_major, qmd_minor;	/* the QMD layout the class reads */
	uint32_t	qmd_bytes;	/* its size */
	uint32_t	slots;		/* launches in flight at most */
	uint32_t	cls_gpfifo;	/* the channel's class */
	uint32_t	subch_class[8];	/* the class bound on each subchannel */
	uint32_t	slot_bytes;	/* the distance between two slots */
	uint32_t	cb0_offset;	/* constant buffer 0 in a slot */
	uint32_t	barriers;	/* the barrier count nvrm_compute_launch sets */
	uint32_t	reserved;	/* zero */
	uint64_t	area_va;	/* the launch area (pushbuffers, QMDs, parameters) */
	uint64_t	sem_va;		/* the channel's progress semaphore */
} nvrm_compute_info;

typedef struct nvrm_compute_launch_result {
	uint32_t	size;		/* sizeof(...); 0 means that */
	uint32_t	slot;		/* the slot of the launch area it used */
	uint64_t	point;		/* the progress point the launch completes
					   at */
	uint64_t	qmd_va;		/* where the GPU was told to find the QMD */
} nvrm_compute_launch_result;

/*
 * The interface of the compute library user (libcuda): a queue, kernels and
 * launches.
 *
 * nvrm_compute_open makes a compute queue on the client: a compute GPFIFO
 * channel (its compute engine object has the class the device lists) and the
 * launch area.  dev is reserved.  The queue must be closed before its client.
 * The class must be one whose QMD layout and launch sequence the library
 * knows; another class is refused with NVRM_E_NOTSUP.
 */
int	nvrm_compute_open(nvrm_client *cl, const nvrm_device *dev,
	    nvrm_compute **cp);
/* Wait for what is in flight, give back the queue's channel and memory.  The
 * queue is closed whatever the answer; the answer is NVRM_OK, or the first
 * error of the waits (NVRM_E_TIMEOUT when launches did not finish in the
 * library's default deadline, NVRM_E_LOST for a dead channel): the work
 * may not have run.  Accepts NULL. */
int	nvrm_compute_close(nvrm_compute *c);

/*
 * Place a kernel's code in GPU memory (system memory; the _in call names
 * NVRM_MEM_SYSMEM or NVRM_MEM_VRAM).  The kernel belongs to the queue; it
 * must be destroyed before the queue is closed.
 */
int	nvrm_compute_kernel_create(nvrm_compute *c,
	    const nvrm_compute_kernel_params *p, nvrm_compute_kernel **kp);
int	nvrm_compute_kernel_create_in(nvrm_compute *c, uint32_t kind,
	    const nvrm_compute_kernel_params *p, nvrm_compute_kernel **kp);
/* The GPU address of the kernel's code (0 for NULL). */
uint64_t nvrm_compute_kernel_code_va(const nvrm_compute_kernel *k);
/* Wait for what is in flight, then free the code.  Accepts NULL.  NVRM_OK, or
 * the error of the wait (NVRM_E_TIMEOUT, NVRM_E_LOST): the GPU may still read
 * the code, so the code is kept mapped until the queue is closed.  The
 * kernel is gone either way; it must not be launched while it is being
 * destroyed, as with free(). */
int	nvrm_compute_kernel_destroy(nvrm_compute_kernel *k);

/*
 * Queue one launch of a kernel and ring the doorbell.  Constant buffer 0 of
 * the launch is made as nvrm_compute_abi.h says: the grid at 0x00, the block
 * at 0x0c and the parameter buffer, copied, at 0x20.  Launches on
 * one queue are serialized inside the library (any thread may call).  When
 * every slot is in flight the call waits for the oldest one, for at most
 * the library's default deadline.
 */
int	nvrm_compute_launch(nvrm_compute *c, nvrm_compute_kernel *k,
	    const nvrm_compute_launch_params *p);
/* Wait until every launch of the queue is done, or the deadline
 * (nanoseconds from now; 0 means the library's default deadline,
 * NVRM_CHAN_WAIT_DEFAULT_NS, never no deadline; UINT64_MAX means none). */
int	nvrm_compute_wait(nvrm_compute *c, uint64_t timeout_ns);
/* The message of the most recent call on the queue: "" when it succeeded. */
const char *nvrm_compute_errmsg(const nvrm_compute *c);

/* Low level: one launch of a described kernel, with the opts of
 * nvrm_chan_submit(); the result's point is waited for with
 * nvrm_compute_wait_point(). */
int	nvrm_compute_launch_desc(nvrm_compute *c, const nvrm_compute_desc *d,
	    const nvrm_submit_opts *o, nvrm_compute_launch_result *r);
int	nvrm_compute_wait_point(nvrm_compute *c, uint64_t point,
	    uint64_t timeout_ns);
int	nvrm_compute_info_get(const nvrm_compute *c, nvrm_compute_info *info);
int	nvrm_compute_status_get(nvrm_compute *c, nvrm_chan_status *st);

/*
 * Build the QMD of a described launch for a compute class, without a queue:
 * the bytes the GPU reads.  qmd_size must be at least the QMD's size
 * (nvrm_compute_info.qmd_bytes of a queue of that class, 384 at most);
 * err (if not NULL) says which field and why when the launch is refused.
 */
int	nvrm_compute_qmd_build(uint32_t cls_compute,
	    const nvrm_compute_desc *d, void *qmd, size_t qmd_size,
	    char *err, size_t errlen);

__END_DECLS

#endif /* _NVRM_NVRM_COMPUTE_H_ */
