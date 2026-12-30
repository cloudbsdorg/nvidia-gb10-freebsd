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

struct nvrm_chip;

/* One row of the chip family table.  A row belongs to one architecture (the
 * chip directory it is in) and either names the implementations it is for
 * (impls, ended by UINT64_MAX) or is the default row of the architecture, for
 * every implementation no other row names.  The classes of a device are the
 * ones of the row its (architecture, implementation) resolves to; a zero
 * class means the family has no such class. */
typedef struct nvrm_family {
	const char	*name;
	uint32_t	cls_gpfifo, cls_compute, cls_eng3d, cls_copy;
	uint32_t	cls_eng2d, cls_m2mf, cls_vdec;
	uint32_t	cls_i2m;	/* the inline-to-memory class */
	uint32_t	cls_usermode;	/* the usermode object's class */
	const uint64_t	*impls;		/* NULL: the default row */
	/* Set by the registry in the rows it lists, never by a chip: */
	uint64_t	architecture;
	const struct nvrm_chip *chip;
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
	uint32_t	rm_sm;	/* the SM version the RM answers (0: none known) */
	/* where rm_sm is from: the test boot of a real card that answered it,
	 * or NULL when it is the value the RM header gives for the chip, which
	 * no card has confirmed (a card may answer another than the header) */
	const char	*sm_run;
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
	const struct nvrm_cs_class *cs;	/* the launch row of its compute
					 * classes, or NULL */
} nvrm_chip;

#define NVRM_CHIP_MAX		16	/* chips, built in and made up */
#define NVRM_CHIP_FAMILIES_MAX	32	/* family rows over all chips */

/* The family rows of every chip, newest chip first. */
const nvrm_family *nvrm_family_rows(unsigned *count);
/* The compute row of a chip: the row of its implementation, else the row of
 * every implementation of its architecture; NULL for none. */
const nvrm_compute_row *nvrm_compute_row_for(uint64_t architecture,
	    uint64_t implementation);
/* Is the architecture one a chip of the registry is? */
int	nvrm_chip_architecture_known(uint64_t architecture);
/* The first row of the architecture that answers this SM version (the RM's
 * code, major << 8 | minor): the key to a chip with no row of its own.  Rows
 * that share an SM version have the same capability.  NULL for none, and for
 * a version that exists only in another architecture. */
const nvrm_compute_row *nvrm_compute_row_for_sm(uint64_t architecture,
	    uint64_t rm_sm);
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
/* The one row a device is: its architecture picks the chip, its
 * implementation the row of that chip (the row that names it, else the
 * default row of the architecture).  Nothing else decides: not the order of
 * the registry, not the classes the device lists, not the board or the PCI
 * subsystem.  NULL for an architecture no chip names. */
const nvrm_family *nvrm_chip_find(uint64_t architecture,
	    uint64_t implementation);
/* The same row, checked against the class list the device reports: every
 * class the row requires (the GPFIFO, compute and copy classes and the
 * usermode class) must be named by the row and listed by the device.  NVRM_OK
 * and a copy of the row (the caller keeps it: the registry's own rows may be
 * rebuilt); or NVRM_E_NOTSUP with the reason in err, naming the architecture
 * or the class and the chip. */
int	nvrm_chip_resolve(uint64_t architecture, uint64_t implementation,
	    const uint32_t *classes, unsigned nclasses,
	    nvrm_family *row, char *err, size_t errlen);
/* The class a channel binds in a slot of the row, or 0 when the row has none
 * or the device does not list it (a slot the row does not require). */
uint32_t nvrm_family_slot_class(const nvrm_family *row, unsigned slot,
	    const uint32_t *classes, unsigned nclasses);
/* The chips, newest first. */
const nvrm_chip *const *nvrm_chip_list(unsigned *count);
/* Add a made-up chip as the newest; refused (-1) when the registry is full. */
int	nvrm_chip_register(const nvrm_chip *chip);
void	nvrm_chip_unregister_all(void);

#endif /* _NVRM_CHIP_H_ */
