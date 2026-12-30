/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_info.h - libnvrm: what a device reports: the limits, the error, reason
 *   and source codes, the values, the device information and the field
 *   descriptors.
 */
#ifndef _NVRM_INFO_H_
#define _NVRM_INFO_H_

#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_version.h>

#define NVRM_MAX_GPUS		32
#define NVRM_MAX_CLASSES	200
#define NVRM_MAX_PAGE_SIZES	8
#define NVRM_MAX_SMEM		8
#define NVRM_STR_MAX		96
#define NVRM_MAX_DECORATORS	4
#define NVRM_NCAPS		7
/* NVRM_2.3: capabilities the library derives from the backend it runs on
 * (the semaphore pool, the OS event).  They follow the NVRM_NCAPS ones in
 * the capability index and name order (nvrm_cap_name()), and live in the
 * appended member lib_caps of nvrm_device_info, so every earlier member
 * keeps its offset. */
#define NVRM_NLIBCAPS		2
#define NVRM_NCAPS_ALL		(NVRM_NCAPS + NVRM_NLIBCAPS)

/* Return values.  0 is success. */
enum nvrm_error {
	NVRM_OK = 0,
	NVRM_E_NOBACKEND,	/* no backend usable, or the named one unknown */
	NVRM_E_OPEN,		/* the control device could not be opened */
	NVRM_E_VERSION,		/* the kernel module is not the built-for RM */
	NVRM_E_IO,		/* an RM call failed */
	NVRM_E_NOMEM,
	NVRM_E_INVAL,
	NVRM_E_NODEV,		/* no longer returned: no GPU is a success with 0 devices */
	NVRM_E_CAPSICUM,	/* the descriptors could not be limited */
	/* Appended, never reordered (the numbers are stable identifiers). */
	NVRM_E_RM,		/* the RM refused a call (the status is in the message) */
	NVRM_E_DENIED,		/* not allowed: the client lacks the open flag, the
				   mapping lacks the access, or this process did
				   not open the client (a fork child) */
	NVRM_E_NOSLOT,		/* no pre-opened spare descriptor is left */
	NVRM_E_RANGE,		/* out of VA space, overlap, or outside the object */
	NVRM_E_NOTSUP,		/* the backend does not provide the operation */
	NVRM_E_BUSY,		/* still in use: unmap or free what depends on it */
	NVRM_E_TIMEOUT,		/* the operation reached its deadline */
	NVRM_E_LOST,		/* the channel is dead */
	NVRM_E_NOENT,		/* there is nothing to report: the client has
				   asked for something it never did */
	NVRM_E_AGAIN,		/* the module answered EAGAIN (its lock was
				   busy, or a resource is short for now):
				   repeat the call */
	NVRM_E__COUNT
};

/* Why a value is not available (0 = it is). */
enum nvrm_reason {
	NVRM_R_NONE = 0,
	NVRM_R_NOT_QUERIED,
	NVRM_R_RM_FAILED,
	NVRM_R_RM_UNSUPPORTED,
	NVRM_R_OS_NOT_REPORTED,
	NVRM_R_FAMILY_UNKNOWN,	/* the GPU matched no chip family table row */
	NVRM_R_INPUT_MISSING,
	NVRM_R_NO_NUMA,
	NVRM_R_BACKEND_NONE,
	NVRM_R_CLASS_ABSENT,
	NVRM_R_OS_CALL_FAILED,	/* the system call to the driver failed */
	NVRM_R_VALUE_UNUSABLE,	/* the RM answered; the library cannot verify it */
	NVRM_R_FAMILY_NO_CLASS,	/* the family is known and has no class of this kind */
	NVRM_R_VERSION_UNPARSED,	/* a version has no readable numeric scheme */
	NVRM_R_VERSION_INCONSISTENT,	/* the version sysctls disagree */
	NVRM_R_FAMILY_NO_VALUE,	/* the family is known but has no value of
				   this kind */
	NVRM_R_NO_SAMPLE,	/* the provider has no sample of it yet */
	NVRM_R_NO_CONTROL,	/* the provider has no control that reports it */
	NVRM_R_SM_VERSION_UNKNOWN,	/* the SM version the RM answers is no
				   row of the architecture's chips */
	NVRM_R__COUNT
};

/* Which layer supplied (or failed to supply) a value. */
enum nvrm_source {
	NVRM_S_RM = 0,		/* an RM control */
	NVRM_S_OS,		/* the OS layer (sysctl, card info) */
	NVRM_S_DERIVED,		/* computed from RM values */
	NVRM_S_FAMILY,		/* the chip family table */
	NVRM_S_BOARD,		/* a PCI-subsystem decorator */
	NVRM_S_SM_VERSION,	/* the SM version the RM answers, as the key to
				   the row of a chip of the architecture */
	NVRM_S__COUNT
};

typedef struct nvrm_u64 {
	uint64_t	value;
	int		reason;		/* enum nvrm_reason; NVRM_R_NONE = ok */
	int		source;		/* enum nvrm_source */
} nvrm_u64;

typedef struct nvrm_str {
	char		value[NVRM_STR_MAX];
	int		reason;
	int		source;
} nvrm_str;

typedef struct nvrm_list {
	uint32_t	count;
	uint64_t	value[NVRM_MAX_CLASSES];
	int		reason;
	int		source;
} nvrm_list;

/* A parsed version and the layer which supplied its source string. */
typedef struct nvrm_version_field {
	nvrm_version	version;
	int		source;
} nvrm_version_field;

#define NVRM_HAVE(f)	((f).reason == NVRM_R_NONE)

/*
 * Device model: abstract device (identity), then class (gpu), then family
 * (chip family table), then board decorators.  Each layer fills or overrides
 * only what it knows; the rest stays unavailable with a reason.  Callers use
 * the abstract and class members only.  The list of members is one definition
 * (nvrm_fields.h) that also generates the JSON schema.
 */
typedef struct nvrm_device_info {
	/* abstract device */
	nvrm_u64	pci_domain, pci_bus, pci_slot, pci_function;
	nvrm_u64	pci_vendor, pci_device;
	nvrm_u64	pci_subsystem_vendor, pci_subsystem_device, pci_revision;
	nvrm_u64	rm_gpu_id;
	nvrm_str	uuid;
	/* class: gpu */
	nvrm_u64	architecture, implementation, chip_id;
	/* sm_version is the RM's numbering, not necessarily CUDA's. */
	nvrm_u64	sm_version_major, sm_version_minor;
	nvrm_u64	gpc_count, tpc_count, sm_count;
	nvrm_u64	cls_gpfifo, cls_compute, cls_eng3d, cls_copy;
	nvrm_list	classes;
	/* family (chip family table) */
	nvrm_str	family;
	/* memory */
	nvrm_u64	vram_size, bar1_size, max_page_size, numa_node;
	nvrm_list	page_sizes;
	/* capabilities: stable index + name (nvrm_cap_name()) */
	nvrm_u64	caps[NVRM_NCAPS];
	/* board decorators that matched (names, static strings) */
	unsigned	ndecorators;
	const char	*decorators[NVRM_MAX_DECORATORS];
	/* NVRM_1.1: appended so every NVRM_1.0 member keeps its offset. */
	nvrm_u64	rm_sm_version;
	nvrm_u64	compute_capability_major, compute_capability_minor;
	/* firmware versions reported by the RM */
	nvrm_version_field vbios, gsp_firmware;
	/* NVRM_2.1: appended, so every earlier member keeps its offset.
	 * device_name is the RM's marketing name; chipset_name is the name of
	 * the chipset (the chip family table's row gives the family). */
	nvrm_str	device_name;
	nvrm_str	chipset_name;
	/* The multiprocessors of a TPC, the warps of a multiprocessor and the
	 * thread blocks a multiprocessor may hold. */
	nvrm_u64	mp_per_tpc;
	nvrm_u64	max_warps_per_mp;
	nvrm_u64	max_blocks_per_mp;
	/* The 2D, the memory-to-memory and the video decode classes. */
	nvrm_u64	cls_eng2d, cls_m2mf, cls_vdec;
	/* The granularity a flush to the GPU must use, in bytes: the host's
	 * cache line size, or the host page size when the cache line size
	 * is not reported. */
	nvrm_u64	nc_flush_granularity;
	/* The shared memory a work group may use, and the sizes a
	 * multiprocessor may be given. */
	nvrm_u64	max_smem_per_wg;
	nvrm_list	sm_smem_sizes;
	/* The zcull (zero cull) information of the graphics engine. */
	nvrm_u64	zcull_width_align_pixels;
	nvrm_u64	zcull_height_align_pixels;
	nvrm_u64	zcull_aliquot_total;
	nvrm_u64	zcull_region_multiplier;	/* the RM's multiplier of the aliquot count: not bytes */
	nvrm_u64	zcull_region_header_bytes;
	nvrm_u64	zcull_subregion_header_bytes;
	/* The video memory in use and the video memory still free. */
	nvrm_u64	vram_used, vram_free;
	/* NVRM_2.3: appended.  The capabilities the library derives from the
	 * backend, at the capability indexes NVRM_NCAPS and after:
	 * semaphores (a GPU semaphore can be released and acquired) and
	 * events (a CPU wait can sleep on an OS event). */
	nvrm_u64	lib_caps[NVRM_NLIBCAPS];
	/* NVRM_2.6: appended.  The implementation of the compute row the
	 * capability is from (UINT64_MAX: the row of every implementation of
	 * the architecture); the capability is that row's, either because it
	 * is the row of the chip itself (source derived) or because the SM
	 * version the RM answered is the one of that row (source
	 * sm_version).  sm_version_agrees: 1 when the SM version the RM
	 * answered is the one of the row the capability is from (the chip's own
	 * row, or the row found by the code), 0 when it is another
	 * (the row is kept and the difference reported). */
	nvrm_u64	compute_capability_row;
	nvrm_u64	sm_version_agrees;
} nvrm_device_info;

/* Describes one member of nvrm_device_info (the one definition that drives
 * the JSON output, the schema and the text view). */
enum nvrm_kind { NVRM_K_U64, NVRM_K_STR, NVRM_K_LIST, NVRM_K_VERSION };
typedef struct nvrm_field {
	const char	*group;
	const char	*name;
	int		kind;		/* enum nvrm_kind */
	size_t		offset;		/* into nvrm_device_info */
	int		hex;		/* text mode prints it in hex */
	const char	*desc;
	/* NVRM_2.0: the value is one of the published chip family names
	 * (the family of a GPU).  The schema pins those names; the family
	 * of the GPU is the same name the driver publishes.
	 *
	 * A flag, not a kind: the kind of a row is part of what a program
	 * bound to NVRM_1.0 knows (the family row is one of its rows), and
	 * a kind it does not know is a kind it cannot read.  The flag is
	 * appended, so every member a 1.0 caller knows keeps its offset. */
	int		chip_family;
} nvrm_field;

#endif /* _NVRM_INFO_H_ */
