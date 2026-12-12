--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -17,13 +17,32 @@
 #include "nv-freebsd.h"
 #include "nv-caps.h"
 #include "nv-firmware.h"
+#include "nv-uvm-interface.h"	/* UVM top half, suspend/resume hooks (gb10) */
 
 #include <sys/consio.h>
 #include <sys/fbio.h>
 #include <sys/linker.h>
 #include <sys/firmware.h>
+#if defined(__amd64__) || defined(__i386__)
+/*
+ * syscons is x86-only: arm64 kernels have vt(4) and no syscons, so this
+ * header and the console fallback in nv_get_screen_info() below are
+ * compiled out there.  arm64 boots by UEFI and takes the EFI framebuffer
+ * path.
+ */
 #include <dev/syscons/syscons.h>
+#endif
 #include <machine/metadata.h>
+#if defined(__aarch64__)
+#include <machine/atomic.h>	/* dsb(sy) */
+#include <vm/vm_phys.h>		/* vm_phys_paddr_to_vm_page() */
+#include "gb10_memattr.h"	/* gb10_bar_memattr(), gb10_range_class(),
+				 * gb10_range_action() for device mmaps */
+
+/* arm64 BAR memory-attribute policy, defined in nvidia_os.c */
+extern int os_arm64_altra_device_wc;
+extern void os_arm64_bar_wc_init(void);
+#endif
 
 uma_zone_t nvidia_stack_t_zone;
 static nvidia_stack_t *__nvidia_init_sp = NULL;
@@ -138,6 +157,18 @@ int nvidia_suspend(device_t dev)
 
     nvidia_modeset_suspend(nv->gpu_id);
 
+    /*
+     * UVM first (uvm-spec 02 section 5): it may veto the sleep with
+     * NV_ERR_NOT_SUPPORTED while a VA space exists; RM's standby runs
+     * only once UVM has quiesced its GPUs.
+     */
+    status = nv_uvm_suspend();
+    if (status != NV_OK) {
+        nvidia_modeset_resume(nv->gpu_id);
+        NV_UMA_ZONE_FREE_STACK(sp);
+        return EBUSY;
+    }
+
     status = rm_power_management(sp, nv, NV_PM_ACTION_STANDBY);
 
     nvidia_pci_save_config_space(sp, dev);
@@ -169,6 +200,8 @@ int nvidia_resume(device_t dev)
 
     if (status == NV_OK)
     {
+        /* RM's GPUs are running again: UVM resumes after RM (02 section 5) */
+        (void)nv_uvm_resume();
         nvidia_modeset_resume(nv->gpu_id);
     }
 
@@ -269,16 +302,30 @@ void nvidia_intr(void *xsc)
     if (sp == NULL)
         return;
 
+    /*
+     * UVM's top half runs BEFORE RM's interrupt service (uvm-spec 02
+     * section 6 item 4): with a UVM callback table installed and this GPU
+     * registered, it takes the replayable-fault, non-replayable-fault and
+     * access-counter interrupts it owns and schedules its bottom halves.
+     * Its result is not needed here: this is an interrupt thread handler
+     * with no handled/not-handled verdict to report, and a GPU with UVM
+     * work still pending raises the interrupt again.
+     */
+    (void)nv_uvm_isr_top_half(nv);
+
     rm_isr(sp, nv, &run_bottom_half);
 
     if (run_bottom_half) {
         /*
-         * As UVM with faulting is currently not supported in this plateform, we can copy
-         * MMU faults after grabbing RM lock. With UVM, this routine should be called
-         * before calling rm_isr and bottom_half should be scheduled unconditionally
-         * with low priority thread as bottom_half can wait for lock
+         * Without UVM, RM copies the non-replayable MMU faults into its
+         * shadow buffer here, after taking the RM lock.  Once UVM owns the
+         * fault buffers (02 section 6 item 5) the glue must not consume
+         * faults itself: the non-replayable ones reach UVM through the
+         * shadow buffer RM fills (GSP-RM does the copy on this GPU), and
+         * UVM drains it from its own bottom half.
          */
-        rm_gpu_copy_mmu_faults(sp, nv, &faultsCopied);
+        if (!nv_uvm_callbacks_installed())
+            rm_gpu_copy_mmu_faults(sp, nv, &faultsCopied);
 
         /* We're not executing in an HW ISR context */
         rm_isr_bh(sp, nv);
@@ -464,6 +511,50 @@ int nvidia_handle_ioctl(
             break;
         }
 
+        case NV_ESC_NUMA_INFO:
+        {
+            /*
+             * NV_ESC_NUMA_INFO (0xd7) is a Linux escape: Linux's driver
+             * answers it in its own ioctl layer (kernel-open/nvidia/nv.c,
+             * "case NV_ESC_NUMA_INFO") with the GPU's NUMA node, because
+             * Linux manages NUMA memory.  FreeBSD does not: every NUMA
+             * hook of this OS layer (os_numa_memblock_size(),
+             * os_numa_add_gpu_memory(), os_numa_remove_gpu_memory(),
+             * os_get_numa_node_memory_usage() in nvidia_os.c) returns
+             * NV_ERR_NOT_SUPPORTED, so there is no NUMA node to report
+             * and no NUMA memory to offline.
+             *
+             * Without this case the escape falls into the default:
+             * branch below: rm_ioctl() hands it to RmIoctl(), which does
+             * not know it either ("unknown NVRM ioctl command: 0xd7" in
+             * open-gpu-kernel-modules
+             * src/nvidia/arch/nvalloc/unix/src/escape.c), and the ioctl
+             * returns EINVAL.  That is what Linux's libcuda sees when it
+             * asks the driver for the NUMA info of the GPU.
+             *
+             * The answer is the one the RM gives for a device with no
+             * NUMA affinity (NV0000_CTRL_NO_NUMA_NODE == -1) and the one
+             * rm_get_gpu_numa_info() gives for a display device on a SoC
+             * (open-gpu-kernel-modules
+             * src/nvidia/arch/nvalloc/unix/src/osapi.c): no node, no
+             * NUMA memory, NUMA management disabled.
+             */
+            nv_ioctl_numa_info_t *api = args;
+
+            if (size != sizeof(nv_ioctl_numa_info_t)) {
+                status = EINVAL;
+                break;
+            }
+
+            memset(api, 0, size);
+            api->nid = -1;    /* NV0000_CTRL_NO_NUMA_NODE */
+            api->status = NV_IOCTL_NUMA_STATUS_DISABLED;
+            api->use_auto_online = 0;
+            api->offline_addresses.numEntries = 0;
+            status = 0;
+            break;
+        }
+
         default:
             status = ((rm_ioctl(sp, nv, &nvffp->nvfp, nr,
                             args, size) == NV_OK) ? 0 : EINVAL);
@@ -777,6 +868,15 @@ int nvidia_modevent(
             sc->nv_state = (void *)&nvidia_ctl_state;
 
             nvidia_sysctl_init();
+#if defined(__aarch64__)
+            /*
+             * arm64: decide the BAR memory-attribute policy (ACPI MCFG +
+             * loader tunable) once, now that the hw.nvidia sysctl node
+             * exists.  Defined in nvidia_os.c.
+             */
+            os_arm64_bar_wc_init();
+#endif
+            nv_uvm_glue_init();
             nvidia_linux_init();
 
             mtx_init(&snapshot_timer_mutex, "nvidia_profiler", NULL, MTX_DEF);
@@ -815,6 +915,7 @@ int nvidia_modevent(
 
             nvidia_sysctl_exit();
             nvidia_linux_exit();
+            nv_uvm_glue_exit();
 
             uma_zdestroy(nvidia_stack_t_zone);
 
@@ -1167,6 +1268,31 @@ static void flush_cpu_cache(void)
     smp_rendezvous(NULL, wbinvd_action_func, NULL, NULL);
     wbinvd_action_func(NULL);
 }
+#elif defined(__aarch64__)
+/*
+ * arm64 has no pmap_invalidate_cache(), and there is no safe
+ * whole-cache flush that could replace it.  None is needed here: the
+ * arm64 pmap performs the data-cache maintenance itself when one of
+ * these pages gets its non-write-back attribute.  The attribute is
+ * applied to the pages through pmap_page_set_memattr()
+ * (sys/arm64/arm64/pmap.c:8619), which updates the page's direct-map
+ * alias via pmap_change_attr() (pmap.c:8657) ->
+ * pmap_change_props_locked() (pmap.c:8708), and that cleans and
+ * invalidates the dcache over the remapped range with
+ * cpu_dcache_wbinv_range() whenever the new attribute is
+ * VM_MEMATTR_UNCACHEABLE (pmap.c:8933-8934) -- the attribute
+ * _convert_caching_to_attr() below now returns for every non-cached
+ * system page.  (pmap_kenter() (pmap.c:2621) performs no cache
+ * maintenance, so the kmem mapping cannot be relied on for it.)  All
+ * that is left for the driver is to complete and order its prior
+ * stores before any later non-cacheable access to the same physical
+ * pages; dsb(sy), the full-system completion barrier from
+ * <machine/atomic.h>, does that.
+ */
+static void flush_cpu_cache(void)
+{
+    dsb(sy);
+}
 #else
 static void flush_cpu_cache(void)
 {
@@ -1180,6 +1306,7 @@ _convert_caching_to_attr
     NvU32 caching
 )
 {
+#if defined(__amd64__) || defined(__i386__)
     switch (caching) {
         case NV_MEMORY_UNCACHED:
             return VM_MEMATTR_UNCACHEABLE;
@@ -1191,6 +1318,28 @@ _convert_caching_to_attr
         case NV_MEMORY_WRITECOMBINED:
             return VM_MEMATTR_WRITE_COMBINING;
     }
+#elif defined(__aarch64__)
+    /*
+     * arm64 has no VM_MEMATTR_WEAK_UNCACHEABLE, and its
+     * VM_MEMATTR_WRITE_COMBINING is an alias for
+     * VM_MEMATTR_WRITE_THROUGH (sys/arm64/include/vm.h:46), which is
+     * cacheable and therefore wrong for uncached or write-combined
+     * requests.  These are system RAM pages, not device BARs, so all
+     * three non-cached types map as Normal non-cacheable
+     * (VM_MEMATTR_UNCACHEABLE); that is also the one attribute for
+     * which the pmap cleans and invalidates the dcache itself (see
+     * flush_cpu_cache() above).
+     */
+    switch (caching) {
+        case NV_MEMORY_UNCACHED:
+        case NV_MEMORY_UNCACHED_WEAK:
+        case NV_MEMORY_WRITECOMBINED:
+            return VM_MEMATTR_UNCACHEABLE;
+        case NV_MEMORY_DEFAULT:
+        case NV_MEMORY_CACHED:
+            return VM_MEMATTR_WRITE_BACK;
+    }
+#endif
 
     return VM_MEMATTR_UNCACHEABLE;
 }
@@ -1597,6 +1746,58 @@ done:
     return status;
 }
 
+#if defined(__aarch64__)
+/*
+ * gb10_memarea_kind - classify the physical ranges of a device mmap for
+ * the arm64 attribute policy of nvidia_mmap_dev_single() below: walk
+ * every PAGE_SIZE step of every range of the area, counting the steps
+ * walked and the ones whose vm_phys_paddr_to_vm_page() (sys/vm/vm_phys.h:
+ * non-NULL exactly for a page the VM system manages as system RAM, NULL
+ * for a device BAR / MMIO hole) is non-NULL - across all ranges - and
+ * hand the two counts to gb10_range_class() (gb10_memattr.h): no managed
+ * RAM page -> GB10_RANGE_BAR, every page managed RAM -> GB10_RANGE_RAM,
+ * both (within one range or across ranges) -> GB10_RANGE_MIXED.  The walk
+ * stops at the first page that makes the area MIXED - the verdict
+ * cannot change back, and one vm_phys_paddr_to_vm_page() lookup per
+ * page (a binary search over the physical-memory segments) is the cost
+ * of the walk, so a large mmap stops paying it once the answer is
+ * known.  An empty area walks no step and classifies as BAR, which
+ * keeps the attribute such an mmap gets today.  gb10_range_action()
+ * (gb10_memattr.h) turns the kind into the action the caller takes.
+ *
+ * Time:  O(area bytes / PAGE_SIZE) page lookups in the worst case (an
+ *        all-RAM or all-BAR area); a mixed area stops at its first
+ *        mixed page.
+ * Space: O(1).
+ */
+static enum gb10_range
+gb10_memarea_kind(const MemoryArea *area)
+{
+    unsigned long ram_pages = 0;
+    unsigned long pages = 0;
+    NvU64 idx;
+    vm_paddr_t pa;
+
+    for (idx = 0; idx < area->numRanges; idx++) {
+        NvU64 start = area->pRanges[idx].start;
+        NvU64 size = area->pRanges[idx].size;
+
+        for (pa = start & ~(vm_paddr_t)PAGE_MASK; pa < start + size;
+             pa += PAGE_SIZE) {
+            pages++;
+            if (vm_phys_paddr_to_vm_page(pa) != NULL)
+                ram_pages++;
+            /* both kinds seen: the area is mixed, and no later page
+             * can undo that - stop here (see the cost note above) */
+            if (ram_pages > 0 && ram_pages < pages)
+                return (GB10_RANGE_MIXED);
+        }
+    }
+
+    return (gb10_range_class(ram_pages, pages));
+}
+#endif /* __aarch64__ */
+
 int nvidia_mmap_dev_single(
     nv_freebsd_file_private_t *nvffp,
     vm_ooffset_t *offset,
@@ -1654,9 +1855,85 @@ int nvidia_mmap_dev_single(
         goto free_sglist;
     }
 
+#if defined(__aarch64__)
+    /*
+     * The mmap usually covers PCIe BAR pages (device registers or a
+     * framebuffer), but it can also cover managed system RAM, and one
+     * attribute must never cross that line: a non-write-back attribute
+     * on managed RAM puts a mismatched alias beside the pages'
+     * write-back direct map, with no cache maintenance (nothing on
+     * this path rewrites the direct map itself) - the Track #1908
+     * hazard.  Classify the area first with
+     * gb10_memarea_kind() above and let gb10_range_action()
+     * (gb10_memattr.h) pick the policy:
+     *
+     *   system RAM  _convert_caching_to_attr(), this file's existing
+     *               system-memory policy (see flush_cpu_cache() above):
+     *               never gb10_bar_memattr() on managed pages.
+     *   BAR         gb10_bar_memattr() (see os_arm64_bar_wc_init() in
+     *               nvidia_os.c): Device-nGnRE for cached, uncached
+     *               and default (a BAR is never cacheable on arm64),
+     *               Normal non-cacheable - arm64's write-combining
+     *               attribute - for write-combined except on Altra,
+     *               and EINVAL for a caching
+     *               class the policy does not know.  The Normal
+     *               non-cacheable attribute _convert_caching_to_attr()
+     *               would return for uncached and write-combined BAR
+     *               requests allows speculative reads and merged writes
+     *               to registers, and on Ampere Altra it is the Track
+     *               #1908 hazard, which is why BARs get their own table.
+     *   mixed       refuse with EINVAL: no single attribute is correct
+     *               for both halves of the area.
+     */
+    {
+        vm_memattr_t attr;
+
+        switch (gb10_range_action(gb10_memarea_kind(&mmap_context->memArea))) {
+            case GB10_MAP_SYSTEM_POLICY:
+                attr = _convert_caching_to_attr(mmap_context->caching);
+                break;
+            case GB10_MAP_BAR_POLICY:
+                switch (gb10_bar_memattr(mmap_context->caching,
+                                         os_arm64_altra_device_wc)) {
+                    case GB10_ATTR_WRITE_BACK:
+                        attr = VM_MEMATTR_WRITE_BACK;
+                        break;
+                    case GB10_ATTR_NORMAL_NC:
+                        attr = VM_MEMATTR_UNCACHEABLE;
+                        break;
+                    case GB10_ATTR_DEVICE:
+                        attr = VM_MEMATTR_DEVICE;
+                        break;
+                    default: /* GB10_ATTR_INVALID */
+                        nv_printf(NV_DBG_ERRORS,
+                            "NVRM: VM: unsupported caching 0x%x for a device mmap\n",
+                            mmap_context->caching);
+                        vm_object_deallocate(*object);
+                        *object = NULL;
+                        status = EINVAL;
+                        goto free_sglist;
+                }
+                break;
+            default: /* GB10_MAP_REFUSE */
+                nv_printf(NV_DBG_ERRORS,
+                    "NVRM: VM: mmap of %llu ranges mixes system RAM and "
+                    "device memory; refusing to map\n",
+                    (unsigned long long)mmap_context->memArea.numRanges);
+                vm_object_deallocate(*object);
+                *object = NULL;
+                status = EINVAL;
+                goto free_sglist;
+        }
+
+        VM_OBJECT_WLOCK(*object);
+        vm_object_set_memattr(*object, attr);
+        VM_OBJECT_WUNLOCK(*object);
+    }
+#else
     VM_OBJECT_WLOCK(*object);
     vm_object_set_memattr(*object, _convert_caching_to_attr(mmap_context->caching));
     VM_OBJECT_WUNLOCK(*object);
+#endif
 
     status = NV_OK;
 
@@ -1718,11 +1995,22 @@ void NV_API_CALL nv_set_dma_address_size(
 )
 {
     struct nvidia_softc *sc = nv->os_state;
-#if defined(NVCPU_X86_64)
-    sc->dma_mask = (((uint64_t)1) << phys_addr_bits) - 1;
-#else
-    sc->dma_mask = 0xffffffffULL;
-#endif
+    /*
+     * RM passes the width of the physical address the GPU can drive
+     * (osDmaSetAddressSize(), osinit.c; 47 bits or more on Blackwell).
+     * Honour it on every architecture: a fixed 32-bit mask on arm64
+     * made nv_set_dma_address_size() report a 4 GB window to nvidia-uvm
+     * (nv-uvm-interface.c dma_addressable_limit) and confined every RM
+     * system-memory allocation below 4 GB on a host whose RAM is far
+     * above it.  64 or more bits mean the whole space; zero or fewer
+     * than 32 bits keep the attach-time 32-bit default.
+     */
+    if (phys_addr_bits >= 64)
+        sc->dma_mask = ~(uint64_t)0;
+    else if (phys_addr_bits < 32)
+        sc->dma_mask = 0xffffffffULL;
+    else
+        sc->dma_mask = (((uint64_t)1) << phys_addr_bits) - 1;
 }
 
 nv_state_t* NV_API_CALL nv_get_adapter_state(
@@ -2314,21 +2602,12 @@ void NV_API_CALL nv_flush_snapshot_timer(void)
     mtx_unlock(&snapshot_timer_mutex);
 }
 
-void NV_API_CALL
-nv_schedule_uvm_isr(nv_state_t *nv)
-{
-}
-
-NV_STATUS NV_API_CALL
-nv_schedule_uvm_drain_p2p(NvU8 *pUuid)
-{
-    return NV_ERR_NOT_SUPPORTED;
-}
-
-void NV_API_CALL
-nv_schedule_uvm_resume_p2p(NvU8 *pUuid)
-{
-}
+/*
+ * nv_schedule_uvm_isr(), nv_schedule_uvm_drain_p2p() and
+ * nv_schedule_uvm_resume_p2p(), the hooks RM calls into the OS layer for
+ * UVM, are defined in nv-uvm-interface.c (gb10): they dispatch to the
+ * callback table nvidia-uvm.ko installs.
+ */
 
 NvBool NV_API_CALL nv_is_rm_firmware_active(
     nv_state_t *nv
@@ -2513,6 +2792,12 @@ void NV_API_CALL nv_get_screen_info(
             return;
         }
     }
+#if defined(__amd64__) || defined(__i386__)
+    /*
+     * syscons console fallback, x86-only (see the include guard at the top
+     * of this file).  When it is compiled out on arm64, control goes from
+     * the EFI framebuffer path above straight to the "not found" exit.
+     */
     {
         const sc_softc_t *sc = sc_get_softc(0, SC_KERNEL_CONSOLE);
 
@@ -2539,6 +2824,7 @@ void NV_API_CALL nv_get_screen_info(
             }
         }
     }
+#endif
 
     *pPhysicalAddress = 0;
     *pFbWidth = *pFbHeight = *pFbDepth = *pFbPitch = *pFbSize = 0;
