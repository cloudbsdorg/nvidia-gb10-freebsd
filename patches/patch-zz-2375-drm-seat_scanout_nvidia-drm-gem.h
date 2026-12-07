--- nvidia-drm/nvidia-drm-gem.h.orig
+++ nvidia-drm/nvidia-drm-gem.h
@@ -68,11 +68,24 @@
 
     struct NvKmsKapiMemory *pMemory;
 
+    /*
+     * CloudBSD (Track #2375): this buffer is, or has been, or is about to be
+     * scanned out.  Set when it is added as a framebuffer (the atomic update
+     * that shows it sets it too) and never cleared: reading it back (mmap, PRIME export, the GEM export ioctls,
+     * a handle to it) needs the seat grant, because its pixels are the
+     * session's screen.  A buffer that was only created is not marked.  The mark lives on the DRM object, not in
+     * the memory internals, so it holds for any memory manager below it.
+     */
+    NvBool cbsdScanout;
+
 #if !defined(NV_DRM_GEM_OBJECT_HAS_RESV)
     nv_dma_resv_t  resv;
 #endif
 };
 
+/* CloudBSD (Track #2375): the PRIME export that asks the seat for a scanned-out buffer. */
+struct dma_buf *nv_drm_gem_prime_export(struct drm_gem_object *gem, int flags);
+
 static inline struct nv_drm_gem_object *to_nv_gem_object(
     struct drm_gem_object *gem)
 {
@@ -182,6 +195,9 @@
 int nv_drm_gem_identify_object_ioctl(struct drm_device *dev,
                                      void *data, struct drm_file *filep);
 
+/* CloudBSD (Track #2375): who may read back a scanned-out buffer. */
+#include "nv_drm_seat_scanout.h"
+
 #endif /* NV_DRM_AVAILABLE */
 
 #endif /* __NVIDIA_DRM_GEM_H__ */
