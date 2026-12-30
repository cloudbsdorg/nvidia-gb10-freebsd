/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chip.h - the chip registry: the framework half of what is known per
 * chip family.  A chip family is one directory, chips/<family>/, that defines
 * one nvrm_chip (its family rows, its compute capability and chipset names,
 * the classes a channel binds and the launch row of its compute classes) and
 * names it once in chips/nvrm_chips.def.  Nothing in the framework names a
 * chip: matching, lookup and registration only walk what the directories
 * supply.  Not installed.
 *
 * The registry is read-only once the library is in use.  nvrm_chip_register()
 * is for a test that adds a made-up chip (tests/libnvrm/fixtures/); it is
 * called before any other call, and nvrm_chip_unregister_all() takes the
 * made-up chips out again.
 */
#ifndef _NVRM_CHIP_H_
#define _NVRM_CHIP_H_

#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm.h>

struct nvrm_cs_class;

/* The slots of the classes a channel is made of (the RM backend binds one
 * class per slot, the first the device lists). */
enum nvrm_class_slot {
	NVRM_RM_CLS_3D = 0,
	NVRM_RM_CLS_COMPUTE,
	NVRM_RM_CLS_I2M,
	NVRM_RM_CLS_2D,
	NVRM_RM_CLS_COPY,
	NVRM_RM_CLS_GPFIFO,
	NVRM_RM_CLS__COUNT
};

/* One row of the chip family table.  Rows are keyed by the pair (cls_gpfifo,
 * cls_compute); a zero class means the family has no such class. */
typedef struct nvrm_family {
	const char	*name;
	uint32_t	cls_gpfifo, cls_compute, cls_eng3d, cls_copy;
	uint32_t	cls_eng2d, cls_m2mf, cls_vdec;
	/* The thread blocks a multiprocessor may hold, and the shared
	 * memory a work group may use and a multiprocessor may be given
	 * (in bytes). */
	uint64_t	max_warps_per_mp;	/* fallback without RM */
	uint64_t	max_blocks_per_mp;
	uint64_t	max_smem_per_wg;
	uint64_t	sm_smem_sizes[NVRM_MAX_SMEM];	/* 0 ends */
	uint64_t	page_sizes[NVRM_MAX_PAGE_SIZES];	/* 0 ends */
} nvrm_family;

/* The CUDA compute capability of a chip, keyed by the RM's architecture and
 * implementation values.  UINT64_MAX as the implementation means every
 * implementation of that architecture. */
typedef struct nvrm_compute_row {
	uint64_t	architecture, implementation;
	uint32_t	major, minor;
} nvrm_compute_row;

/* The name of a chipset, keyed by the same pair. */
typedef struct nvrm_chipset_chip {
	uint64_t	implementation;
	const char	*name;
} nvrm_chipset_chip;

typedef struct nvrm_chipset_arch {
	uint64_t		architecture;
	const nvrm_chipset_chip	*chips;
	unsigned		count;
} nvrm_chipset_arch;

/* Everything one chip family dir supplies. */
typedef struct nvrm_chip {
	const char		*dir;		/* the directory's name */
	const nvrm_family	*families;	/* the rows, newest first */
	unsigned		nfamilies;
	const nvrm_compute_row	*compute;
	unsigned		ncompute;
	nvrm_chipset_arch	chipset;	/* count 0: none */
	/* The class this family binds in each slot of a channel, 0 for none. */
	uint32_t		chan_class[NVRM_RM_CLS__COUNT];
	uint32_t		usermode_class;	/* 0: none */
	const struct nvrm_cs_class *cs;	/* the launch row of its compute
					 * classes, or NULL */
} nvrm_chip;

#define NVRM_CHIP_MAX		16	/* chips, built in and made up */
#define NVRM_CHIP_FAMILIES_MAX	32	/* family rows over all chips */

/* The family rows of every chip, newest chip first. */
const nvrm_family *nvrm_family_rows(unsigned *count);
int	nvrm_compute_capability_for(uint64_t architecture,
	    uint64_t implementation, uint32_t *major, uint32_t *minor);
/* The name of the chipset for an architecture and an implementation; NULL
 * when no chip has a row for the pair. */
const char *nvrm_chipset_name_for(uint64_t architecture,
	    uint64_t implementation);
/* The (architecture, implementation) pairs the chipset names and the compute
 * capability rows know, two numbers per pair (the test walks them). */
unsigned nvrm_chipset_pairs(uint64_t *pairs, unsigned max);
unsigned nvrm_compute_pairs(uint64_t *pairs, unsigned max);
/* The class a channel binds in a slot: the first chip's class for it that
 * the device lists, or 0 when it lists none. */
uint32_t nvrm_chip_chan_class(unsigned slot, const uint32_t *classes,
	    unsigned nclasses);
/* The class of the usermode object: the first chip's class for it that the
 * device lists (the one NVIDIA's own code allocates for the family), or 0
 * when it lists none.  Never a class of a chip the device is not. */
uint32_t nvrm_chip_usermode_class(const uint32_t *classes, unsigned nclasses);
/* The chips, newest first. */
const nvrm_chip *const *nvrm_chip_list(unsigned *count);
/* Add a made-up chip as the newest; refused (-1) when the registry is full. */
int	nvrm_chip_register(const nvrm_chip *chip);
void	nvrm_chip_unregister_all(void);

#endif /* _NVRM_CHIP_H_ */
