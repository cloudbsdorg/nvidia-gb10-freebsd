--- nvidia/nv-freebsd.h.orig
+++ nvidia/nv-freebsd.h
@@ -140,6 +140,7 @@ struct nvidia_alloc {
     vm_memattr_t attr;
     uint32_t num_pages;
     uint32_t size;
+    uint32_t unit_pages;        /* non-contiguous: pages per kmem unit (page_size) */
     int alloc_type_contiguous;
     struct nvidia_pte *pte_array;
     struct sglist *sg_list;
