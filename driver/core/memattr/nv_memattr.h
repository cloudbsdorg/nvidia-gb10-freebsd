/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nv_memattr.h - arm64 memory-attribute policy for the FreeBSD OS layer
 * (nvidia_os.c os_map_kernel_space, nvidia_subr.c nvidia_mmap_dev_single)
 * when it maps a physical range.  The range is expected to be an NVIDIA
 * PCIe BAR (device registers or a framebuffer aperture), but it can turn
 * out to be managed system RAM, and then a different policy applies - see
 * the nv_memattr_range_action() choice table below.
 *
 * Why a policy of our own: on arm64 the attribute has to describe device
 * memory, and the obvious choices are wrong.  VM_MEMATTR_WRITE_COMBINING
 * aliases VM_MEMATTR_WRITE_THROUGH (sys/arm64/include/vm.h:46) and is
 * cacheable; VM_MEMATTR_UNCACHEABLE is Normal non-cacheable, which is the
 * arm64 write-combining attribute for a BAR but also permits speculative
 * reads and merged writes - and on a system whose
 * platform layer reports Normal accesses to PCIe BARs as unsafe (the flag
 * wc_unsafe below), which needs VM_MEMATTR_DEVICE (Device-nGnRE) even
 * for write-combining requests.  On a system that does not need that
 * fix, keeping Normal-NC for write-combining preserves the performance
 * the request asked for; nothing here changes x86, where NVIDIA's own
 * PAT_* mapping in os_map_kernel_space() stays in charge.
 *
 * This header is deliberately pure - no kernel includes, no globals - so
 * tests/memattr_policy_test.sh can compile it into a userland program
 * and check the table below.  Mapping the returned class to a
 * VM_MEMATTR_* value stays with the (arm64-only) kernel-side callers:
 *
 *   NV_MEMATTR_DEVICE     -> VM_MEMATTR_DEVICE      (Device-nGnRE)
 *   NV_MEMATTR_NORMAL_NC  -> VM_MEMATTR_UNCACHEABLE (Normal non-cacheable)
 *   NV_MEMATTR_WRITE_BACK -> VM_MEMATTR_WRITE_BACK
 *   NV_MEMATTR_INVALID    -> caller errors out, as it does today
 *
 * System-RAM mappings in nvidia_subr.c keep using _convert_caching_to_attr()
 * where the file already applies it; for the two mapping entry points above
 * the caller first walks the range's pages with vm_phys_paddr_to_vm_page()
 * (sys/vm/vm_phys.h), counting the managed-RAM pages and the PAGE_SIZE
 * steps walked, and feeds the two counts to nv_memattr_range_class();
 * nv_memattr_range_action() then picks the policy for the kind it returns:
 * every page managed RAM -> the system-memory policy (nv_memattr_ram(),
 * or _convert_caching_to_attr()), no managed RAM page -> the BAR policy
 * (nv_memattr_bar()), a mix of RAM and non-RAM -> refuse the mapping.
 */

#ifndef _NV_MEMATTR_H_
#define	_NV_MEMATTR_H_

/*
 * The caching classes of a mapping request, by value: these are NVIDIA's
 * NV_MEMORY_* constants from the driver tarball's
 * common/inc/os/nv_memory_type.h (MIT), repeated here so the header stays
 * standalone (and testable in userland) instead of including driver or
 * kernel headers.
 */
#define	NV_MEMATTR_CACHING_CACHED		0u	/* NV_MEMORY_CACHED */
#define	NV_MEMATTR_CACHING_UNCACHED		1u	/* NV_MEMORY_UNCACHED */
#define	NV_MEMATTR_CACHING_WRITECOMBINED	2u	/* NV_MEMORY_WRITECOMBINED */
#define	NV_MEMATTR_CACHING_DEFAULT		6u	/* NV_MEMORY_DEFAULT */

/*
 * The attribute classes an arm64 mapping may get.  INVALID is returned for
 * any caching class a policy does not know (including NV_MEMORY_WRITEBACK 5
 * and NV_MEMORY_UNCACHED_WEAK 7, which os_map_kernel_space() rejects today
 * and which are system-RAM concepts); the caller must then fail the mapping
 * instead of guessing an attribute.
 */
enum nv_memattr {
	NV_MEMATTR_INVALID	= -1,
	NV_MEMATTR_DEVICE	= 0,	/* arm64 Device-nGnRE */
	NV_MEMATTR_NORMAL_NC	= 1,	/* arm64 Normal non-cacheable */
	NV_MEMATTR_WRITE_BACK	= 2	/* cacheable, for CACHED requests */
};

/*
 * nv_memattr_bar - the arm64 attribute class for mapping a PCIe BAR.
 *
 * caching_class is one of the NV_MEMATTR_CACHING_* values above (callers pass
 * the request's NV_MEMORY_* class through unchanged).  wc_unsafe is non-zero
 * when the platform layer says write-combining BAR mappings are unsafe; the
 * flag comes from the platform quirk and the tunable of the OS layer
 * (nvidia_os.c).
 *
 *   request         wc_unsafe = 0   wc_unsafe = 1
 *   CACHED          DEVICE           DEVICE      (a BAR is never cacheable)
 *   UNCACHED        DEVICE           DEVICE
 *   DEFAULT (BAR)   DEVICE           DEVICE
 *   WRITECOMBINED   NORMAL_NC        DEVICE
 *   anything else   INVALID          INVALID
 *
 * Time:  O(1) - one switch on a fixed value set.
 * Space: O(1).
 */
static __inline enum nv_memattr
nv_memattr_bar(unsigned caching_class, int wc_unsafe)
{

	switch (caching_class) {
	case NV_MEMATTR_CACHING_CACHED:
		/*
		 * The open core does ask for CACHED on a PCIe BAR: osMapGPU()
		 * (src/nvidia/arch/nvalloc/unix/src/os.c) maps BAR0 for a user
		 * client with modeFlag NV_FALSE == NV_MEMORY_CACHED, and that
		 * is the 64 KB USERMODE register window every Vulkan and CUDA
		 * process maps first (observed 2026-11-19: pa 0x40bb0000 =
		 * BAR0+0xbb0000, caching 0).  x86 gets away with write-back
		 * there because the MTRRs make the BAR uncached anyway; arm64
		 * has no MTRR, and on a platform with that quirk a cacheable load from a
		 * register page is a synchronous external abort (ESR
		 * 0x92000410 -> SIGBUS BUS_OBJERR, the vulkaninfo crash of
		 * Track #2101).  A BAR is never cacheable on arm64: CACHED
		 * on a BAR is Device-nGnRE, like UNCACHED.  The other CACHED
		 * mappings the RM can ask for (SMBIOS and ACPI tables, a
		 * coherent-link framebuffer window) do not happen on FreeBSD
		 * arm64 today: os_get_smbios_header(),
		 * os_get_acpi_rsdp_from_uefi() and os_numa_memblock_size()
		 * return NOT_SUPPORTED.  Those pages are not vm_phys-managed
		 * either (firmware regions are excluded from phys_avail), so
		 * the range check would call them a BAR.  Implementing any of
		 * those needs a third range kind (firmware or coherent window,
		 * Normal write-back) before this cell applies to them.
		 */
	case NV_MEMATTR_CACHING_UNCACHED:
	case NV_MEMATTR_CACHING_DEFAULT:
		/*
		 * Uncached BAR registers, and the default class for a BAR,
		 * are device memory on every arm64 system: Device-nGnRE.
		 */
		return (NV_MEMATTR_DEVICE);
	case NV_MEMATTR_CACHING_WRITECOMBINED:
		/*
		 * Normal non-cacheable is arm64's write-combining attribute
		 * (merging, no speculative access reordering guarantees that
		 * registers need) and is what a working system should get;
		 * when the platform says it is unsafe for BARs, so there
		 * the request falls back to Device-nGnRE.
		 */
		return (wc_unsafe ? NV_MEMATTR_DEVICE : NV_MEMATTR_NORMAL_NC);
	default:
		return (NV_MEMATTR_INVALID);
	}
}

/*
 * nv_memattr_ram - the arm64 attribute class for mapping managed system
 * RAM: the os_map_kernel_space() equivalent of nvidia_subr.c's
 * _convert_caching_to_attr().  Cached and the default class stay
 * write-back; uncached and write-combined become Normal non-cacheable
 * (VM_MEMATTR_UNCACHEABLE) - never Device-nGnRE and never the cacheable
 * VM_MEMATTR_WRITE_COMBINING alias.  A BAR attribute must never reach a
 * managed RAM page: pmap_page_set_memattr() rewrites the page's DMAP alias
 * to match and pv_memattr outlives the mapping, so Device-nGnRE (or a
 * mismatched Normal alias) on RAM makes every later unaligned kernel access
 * to that page fault - the Track #1908 hazard.  Any class
 * os_map_kernel_space() rejects on x86 (NV_MEMORY_WRITEBACK 5,
 * NV_MEMORY_UNCACHED_WEAK 7, ...) is INVALID so the caller fails the
 * mapping as it does today.
 *
 *   request         attribute
 *   CACHED          WRITE_BACK
 *   DEFAULT         WRITE_BACK
 *   UNCACHED        NORMAL_NC
 *   WRITECOMBINED   NORMAL_NC
 *   anything else   INVALID
 *
 * Time:  O(1) - one switch on a fixed value set.
 * Space: O(1).
 */
static __inline enum nv_memattr
nv_memattr_ram(unsigned caching_class)
{

	switch (caching_class) {
	case NV_MEMATTR_CACHING_CACHED:
	case NV_MEMATTR_CACHING_DEFAULT:
		return (NV_MEMATTR_WRITE_BACK);
	case NV_MEMATTR_CACHING_UNCACHED:
	case NV_MEMATTR_CACHING_WRITECOMBINED:
		return (NV_MEMATTR_NORMAL_NC);
	default:
		return (NV_MEMATTR_INVALID);
	}
}

/*
 * nv_memattr_range - what the caller's page walk decided about a physical range
 * the driver was asked to map.  The kernel-side per-page predicate is
 * `vm_phys_paddr_to_vm_page(pa) != NULL` (sys/vm/vm_phys.h: non-NULL
 * exactly for a page the VM system manages as system RAM, NULL for a
 * device BAR / MMIO hole), walked over every page of [start, start+size)
 * by the caller in nvidia_os.c / nvidia_subr.c.  The caller counts the
 * predicate's hits and the steps it walked and hands the two counts to
 * nv_memattr_range_class() below, so the classification stays pure and
 * testable:
 *
 *   NV_MEMATTR_RANGE_RAM    every page of the range is managed system RAM
 *   NV_MEMATTR_RANGE_BAR    no page is managed RAM (a PCIe BAR / device MMIO)
 *   NV_MEMATTR_RANGE_MIXED  some pages are RAM and some are not
 */
enum nv_memattr_range {
	NV_MEMATTR_RANGE_MIXED	= -1,
	NV_MEMATTR_RANGE_BAR		= 0,
	NV_MEMATTR_RANGE_RAM		= 1
};

/*
 * nv_memattr_range_class - classify a physical range from two counts:
 * ram_pages, the number of pages of the range whose
 * vm_phys_paddr_to_vm_page() was non-NULL (managed system RAM), and
 * pages, the total number of PAGE_SIZE steps the caller walked over
 * [start, start+size).
 *
 *   ram_pages == 0      NV_MEMATTR_RANGE_BAR    nothing in the range is RAM
 *   ram_pages == pages  NV_MEMATTR_RANGE_RAM    everything in the range is RAM
 *   anything else       NV_MEMATTR_RANGE_MIXED
 *
 * pages == 0 gives NV_MEMATTR_RANGE_BAR: an empty range maps nothing as RAM,
 * so the caller keeps the attribute such a request gets today.  An
 * over-count (ram_pages > pages, a caller bug) is neither == 0 nor
 * == pages, so it lands on NV_MEMATTR_RANGE_MIXED and the mapping is refused:
 * the table fails closed.
 *
 * Time:  O(1) - two comparisons.
 * Space: O(1).
 */
static __inline enum nv_memattr_range
nv_memattr_range_class(unsigned long ram_pages, unsigned long pages)
{

	if (ram_pages == 0)
		return (NV_MEMATTR_RANGE_BAR);
	if (ram_pages == pages)
		return (NV_MEMATTR_RANGE_RAM);
	return (NV_MEMATTR_RANGE_MIXED);
}

/*
 * nv_memattr_map_action - what the OS layer must do with a mapping request, given
 * the kind of the range it was handed:
 *
 *   NV_MEMATTR_MAP_SYSTEM_POLICY  the range is managed RAM: use the system-RAM
 *                           attribute policy (nv_memattr_ram() here, or
 *                           nvidia_subr.c's _convert_caching_to_attr()),
 *                           never nv_memattr_bar().
 *   NV_MEMATTR_MAP_BAR_POLICY     the range is a BAR: use nv_memattr_bar().
 *   NV_MEMATTR_MAP_REFUSE         the range mixes RAM and non-RAM; no single
 *                           attribute is correct for both halves, so the
 *                           caller fails the mapping (NULL / EINVAL) with
 *                           one nv_printf.
 */
enum nv_memattr_map_action {
	NV_MEMATTR_MAP_REFUSE		= -1,
	NV_MEMATTR_MAP_BAR_POLICY	= 0,
	NV_MEMATTR_MAP_SYSTEM_POLICY	= 1
};

/*
 * nv_memattr_range_action - the choice table: map a range kind to the action its
 * mapping takes.  Pure, so tests/memattr_policy_test.sh can check the table
 * (RAM -> system policy; BAR -> BAR policy; mixed -> refuse) with no kernel.
 *
 * Time:  O(1).
 * Space: O(1).
 */
static __inline enum nv_memattr_map_action
nv_memattr_range_action(enum nv_memattr_range kind)
{

	switch (kind) {
	case NV_MEMATTR_RANGE_RAM:
		return (NV_MEMATTR_MAP_SYSTEM_POLICY);
	case NV_MEMATTR_RANGE_BAR:
		return (NV_MEMATTR_MAP_BAR_POLICY);
	default:
		return (NV_MEMATTR_MAP_REFUSE);
	}
}

#endif /* !_NV_MEMATTR_H_ */
