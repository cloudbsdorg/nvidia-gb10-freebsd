--- src/nvidia/src/kernel/gpu/gsp/kernel_gsp.c.orig
+++ src/nvidia/src/kernel/gpu/gsp/kernel_gsp.c
@@ -8243,10 +8243,19 @@ kgspAllocBootArgsCommon
             heapSizeMB = NV_REG_STR_GSP_SYSMEM_HEAP_SIZE_MB_DEFAULT;
         }
 
+        //
+        // FreeBSD GB10 bring-up: the heap is handed to GSP as one base and
+        // size, so it must be contiguous as the GPU sees it (checked below).
+        // Upstream asks for a non-contiguous allocation and relies on the OS
+        // DMA layer (an IOMMU) to make it contiguous in bus-address space.
+        // The FreeBSD OS layer has no such mapping (nv_dma_map_alloc() is
+        // not supported; GPU address == physical address), so ask for
+        // physically contiguous pages instead.
+        //
         NV_ASSERT_OK_OR_GOTO(nvStatus,
             memdescCreate(&pKernelGsp->pSysmemHeapDescriptor,
                           pGpu, (NvU64)heapSizeMB << 20, 0,
-                          NV_FALSE, ADDR_SYSMEM, NV_MEMORY_UNCACHED,
+                          NV_TRUE, ADDR_SYSMEM, NV_MEMORY_UNCACHED,
                           memdescFlags),
                           exit_cleanup);
 
