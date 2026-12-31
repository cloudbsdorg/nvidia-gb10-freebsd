/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_cs.h - the compute classes the launch path knows: one row per
 * family of classes that share a QMD layout and a launch sequence.  The
 * core (nvrm_compute.c) names no chip: everything that depends on the class
 * is behind a row the chips name (chips/shared/), the way the channel's
 * classes are in the RM backend.  Not installed.
 */
#ifndef _NVRM_CS_H_
#define _NVRM_CS_H_

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_compute.h>

/* The most a QMD takes, and the alignment of its address. */
#define NVRM_CS_QMD_MAX_BYTES	384
#define NVRM_CS_QMD_MAX_DWORDS	(NVRM_CS_QMD_MAX_BYTES / 4)
#define NVRM_CS_QMD_ALIGN	256

/* The most dwords a launch sequence takes (the slot's pushbuffer holds 32). */
#define NVRM_CS_MAX_WORDS	32

/* The local memory area of a queue, as the launch names it: where it is and
 * the bytes of it for each TPC.  A launch of a kernel with local memory sets
 * them first. */
/* The local memory of a thread is a multiple of 16 bytes (NAK qmd.rs,
 * set_slm_size: next_multiple_of(0x10)); MAX_SM_COUNT of the area is the row's
 * (lmem_max_sm). */
#define NVRM_LMEM_ALIGN		16U
/* What NVK sets as MAX_SM_COUNT, for every class (nvk_queue.c): the value the
 * rows carry. */
#define NVRM_LMEM_MAX_SM_COUNT	0xffU
/* The call-return stack of a warp on the classes of the rows (see
 * nvrm_compute_lmem.c for why it is 0). */
#define NVRM_LMEM_CRS_BYTES	0U
/* The bytes for each TPC the methods carry: SIZE_UPPER 7:0 and SIZE_LOWER
 * 31:0 of SET_SHADER_LOCAL_MEMORY_NON_THROTTLED_A/B. */
#define NVRM_LMEM_SIZE_BITS	40

typedef struct nvrm_cs_lmem {
	uint64_t	va;
	uint64_t	bytes_per_tpc;
} nvrm_cs_lmem;

#define NVRM_CS_LAUNCH_NEW_CODE	0x1	/* the code is new: drop the
						   instruction cache too */

/* A chip names a row for its exact compute classes. Its layout describes
 * every field used by the encoder and fake reader within qmd_bytes.
 * The window bases govern both VA exclusion and the launch methods.
 * The signal method must schedule the descriptor before WAIT_FOR_IDLE. */
typedef struct nvrm_cs_class {
	const struct nvrm_qmd_layout *layout;
	uint64_t	shared_window, local_window;
	uint32_t	signal_method, signal_data;
	const char	*name;
	const uint32_t	*classes;	/* the classes this row serves: exactly
					   these, no range */
	unsigned	nclasses;
	uint32_t	qmd_major, qmd_minor, qmd_bytes;
	/* MAX_SM_COUNT of SET_SHADER_LOCAL_MEMORY_NON_THROTTLED_C: the SMs the
	 * bytes for each TPC are for.  NVK sets 0xff for every class
	 * (nvk_queue.c); the row says it, so a class that needs another says so
	 * here. */
	uint32_t	lmem_max_sm;
	/* The pushbuffer of a launch of the QMD at qmd_va on the
	 * subchannel; returns the number of dwords (at most
	 * NVRM_CS_MAX_WORDS).  With NVRM_CS_LAUNCH_NEW_CODE the launch first
	 * drops the engine's shader caches: the code at the program address
	 * may not be what they hold (see nvrm_compute_launch). */
	unsigned (*launch_words)(uint32_t cls, unsigned subch,
	    uint64_t qmd_va, unsigned flags, const nvrm_cs_lmem *lmem,
	    uint32_t *w);
} nvrm_cs_class;

/* The caller validates k and zeroes row->qmd_bytes first. */
void nvrm_cs_build(const nvrm_cs_class *row, uint32_t cls,
    const nvrm_compute_desc *k, uint32_t *qmd);
unsigned nvrm_cs_launch_words(uint32_t cls, unsigned subch, uint64_t qmd_va,
    unsigned flags, const nvrm_cs_lmem *lmem, uint32_t *w);
const struct nvrm_family *nvrm_cs_family(uint32_t cls);

/*
 * The size of the local memory area of a device for a thread's local memory
 * of per_thread bytes, as NVK makes it (nvk_device.c nvk_slm_area_ensure):
 * a warp holds 32 threads' bytes plus the call-return stack of the
 * warp (crs_bytes), aligned to 0x200; an SM holds as many warps as it runs; a TPC
 * holds mp_per_tpc SMs, aligned to 0x8000; the area is one TPC's bytes for each
 * TPC, aligned to 0x20000.  The numbers of the device are the RM's own (warps,
 * SMs for each TPC, TPCs).  0 when a number is 0 or the area does not fit 64
 * bits.
 */
typedef struct nvrm_lmem_size {
	uint64_t	per_warp, per_tpc, total;
} nvrm_lmem_size;
int nvrm_lmem_size_for(uint32_t per_thread, uint32_t crs_bytes,
    uint32_t warps_per_mp, uint32_t mp_per_tpc, uint32_t tpcs,
    nvrm_lmem_size *out);

/* The compute queue and a kernel of it (the tests look into them). */
struct nvrm_compute {
	nvrm_chan	*ch;
	nvrm_client	*cl;
	uint32_t	cls;
	const nvrm_cs_class *row;
	nvrm_mem	*mem;
	uint64_t	va;
	pthread_mutex_t	lock;
	unsigned	next;
	uint64_t	last_point;
	unsigned	leaked;		/* kernels whose code was kept mapped */
	struct nvrm_compute_kernel *kept;	/* ... and which they are */
	uint64_t	slot_point[NVRM_COMPUTE_SLOTS];
	/* the local memory area: sized for lmem_per_thread bytes of each
	 * thread, grown by nvrm_compute_lmem_ensure */
	nvrm_mem	*lmem_mem;
	uint64_t	lmem_va, lmem_bytes;
	uint32_t	lmem_per_thread;
	nvrm_cs_lmem	lmem;
	char		errmsg[160];
};

struct nvrm_compute_kernel {
	nvrm_compute	*c;
	nvrm_mem	*mem;
	uint64_t	va;
	char		name[64];
	struct nvrm_compute_kernel *next;	/* the queue's list of kept kernels */
	uint32_t	gprs, shared_bytes, local_bytes, param_bytes;
	uint64_t	const_va;	/* constant buffer 1 of every launch: the
					   module's constant data, after the code
					   in the same memory; 0 when none */
	uint32_t	const_size;	/* its size, a multiple of the cbuf unit */
	int		launched;	/* the engine has run this code since it
					   was written: a later launch need not
					   drop the caches (a miss refetches the
					   code from memory) */
};

/* The row that serves a class, or NULL when the library has none (a class
 * that is in no row's list). */
const nvrm_cs_class *nvrm_cs_class_find(uint32_t cls);
/* The lowest and the highest class any row serves (for the tests: a class
 * below the lowest or above the highest is in no row). */
uint32_t nvrm_cs_class_lowest(void);
uint32_t nvrm_cs_class_highest(void);
/* The classes the rows serve as text, ascending and comma separated (for the refusal's
 * message); the text is cut to fit len. */
void nvrm_cs_class_list(char *buf, size_t len);

#endif /* _NVRM_CS_H_ */
