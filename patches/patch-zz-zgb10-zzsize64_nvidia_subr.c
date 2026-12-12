--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -1103,7 +1103,7 @@ void NV_API_CALL nv_free_kernel_mapping(
 )
 {
     vm_offset_t virtual_address;
-    uint32_t size;
+    vm_size_t size;
 
     if (pPrivate != NULL) {
         virtual_address = (vm_offset_t)address & ~PAGE_MASK;
@@ -1433,7 +1433,7 @@ static NvS32 nv_alloc_contig_pages(
     struct nvidia_alloc *at;
     vm_memattr_t attr;
     vm_offset_t address;
-    NvU32 size = (count * PAGE_SIZE);
+    vm_size_t size = ptoa((vm_size_t)count);
     int flags = (zero ? M_ZERO : 0);
     int status;
     vm_size_t align = nv_alloc_unit(page_size);
@@ -1558,7 +1558,8 @@ static NvS32 nv_alloc_system_pages(
     vm_offset_t address;
     uint32_t i;
     vm_memattr_t attr;
-    uint32_t size = (count * PAGE_SIZE);
+    /* 64-bit: a 32-bit byte count wraps at 4 GiB, and the free path then freed nothing */
+    vm_size_t size = ptoa((vm_size_t)count);
     int flags = (zero ? M_ZERO : 0);
     int status;
     vm_size_t unit = nv_alloc_unit(page_size);
@@ -1664,7 +1665,7 @@ static NvS32 nv_free_system_pages(
     uint32_t i, count;
     uint32_t ppu = (at->unit_pages != 0) ? at->unit_pages : 1;
 
-    count = at->size / PAGE_SIZE;
+    count = at->num_pages;
 
     NV_VM_OBJECT_DEALLOCATE(at->object);
     NV_SGLIST_FREE(at->sg_list);
@@ -1743,7 +1744,7 @@ NV_STATUS NV_API_CALL nv_alias_pages(
             (M_WAITOK | M_ZERO));
 
     at->num_pages = count;
-    at->size = (uint32_t)size;
+    at->size = size;
     at->alloc_type_contiguous = 1;
     at->attr = attr;
     at->flags.aliased = NV_TRUE;
