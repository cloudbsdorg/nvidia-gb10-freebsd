--- nvidia-drm/nvidia-drm-gem-dma-buf.c.orig
+++ nvidia-drm/nvidia-drm-gem-dma-buf.c
@@ -539,6 +539,15 @@
         goto done;
     }
 
+    /*
+     * CloudBSD (Track #2375): exporting a scanned-out buffer hands its
+     * pixels to the caller's own NVKMS client.
+     */
+    if (nv_drm_seat_scanout_refuses(nvKms, nv_dma_buf->base.cbsdScanout)) {
+        ret = -EPERM;
+        goto done;
+    }
+
     if (drm_core_check_feature(dev, DRIVER_MODESET)) {
         if (!nv_dma_buf->base.pMemory || nv_dma_buf->pages != NULL) {
             if (nv_dma_buf->pages == NULL) {
