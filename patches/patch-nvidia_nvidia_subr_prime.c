--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -18,6 +18,7 @@
 #include "nv-caps.h"
 #include "nv-firmware.h"
 #include "nv-uvm-interface.h"	/* UVM top half, suspend/resume hooks (gb10) */
+#include "gb10_pageimport.h"	/* cross-GPU import core, docs/PRIME-IMPORT.md */
 
 #include <sys/consio.h>
 #include <sys/fbio.h>
@@ -2202,6 +2203,19 @@ void NV_API_CALL nv_unregister_peer_io_mem(
 {
 }
 
+/*
+ * Cross-GPU buffer import (PRIME), Track #2228, docs/PRIME-IMPORT.md.  The
+ * logic is in gb10_pageimport.h and the FreeBSD side in gb10_pageimport_os.c
+ * (our own files; nv_import_pages() and nv_unimport_pages() are there too).
+ * The SGT path below is the RM's entry into it: the RM calls
+ * nv_dma_import_sgt() (take the owner's reference), nv_register_sgt() (wire
+ * the pages, fill the physical address array), and at the end
+ * nv_unregister_sgt() (unwire) and nv_dma_release_sgt() (drop the
+ * reference); a failure after the registration unregisters and then
+ * releases, a failed registration only releases.  The old stub returned
+ * success from nv_register_sgt() without filling the array.  The "sg_table"
+ * the RM passes through is a struct gb10_pi_desc.
+ */
 NV_STATUS NV_API_CALL nv_register_sgt(
     nv_state_t *nv,
     NvU64      *phys_addr,
@@ -2213,7 +2227,8 @@ NV_STATUS NV_API_CALL nv_register_sgt(
     NvBool      is_peer_mmio
 )
 {
-    return NV_OK;
+    return gb10_pi_os_register(import_sgt, page_count, phys_addr, priv_data,
+                               is_peer_mmio);
 }
 
 void NV_API_CALL nv_unregister_sgt(
@@ -2223,6 +2238,7 @@ void NV_API_CALL nv_unregister_sgt(
     void  *priv_data
 )
 {
+    gb10_pi_os_unregister(priv_data, (void **)import_sgt, import_priv);
 }
 
 
@@ -2446,7 +2462,8 @@ NV_STATUS NV_API_CALL nv_dma_import_sgt
     struct drm_gem_object *gem
 )
 {
-    return NV_ERR_NOT_SUPPORTED;
+    /* sgt is a struct gb10_pi_desc, see nv_register_sgt(). */
+    return gb10_pi_os_import(sgt);
 }
 
 NV_STATUS NV_API_CALL nv_dma_import_dma_buf
@@ -2481,6 +2498,7 @@ void NV_API_CALL nv_dma_release_sgt
     struct drm_gem_object *gem
 )
 {
+    gb10_pi_os_release(sgt);
 }
 
 void NV_API_CALL nv_dma_release_dma_buf
