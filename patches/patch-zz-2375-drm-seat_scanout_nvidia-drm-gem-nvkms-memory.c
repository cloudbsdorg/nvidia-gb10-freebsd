--- nvidia-drm/nvidia-drm-gem-nvkms-memory.c.orig
+++ nvidia-drm/nvidia-drm-gem-nvkms-memory.c
@@ -684,6 +684,15 @@
         goto done;
     }
 
+    /*
+     * CloudBSD (Track #2375): exporting a scanned-out buffer hands its
+     * pixels to the caller's own NVKMS client.
+     */
+    if (nv_drm_seat_scanout_refuses(nvKms, nv_nvkms_memory->base.cbsdScanout)) {
+        ret = -EPERM;
+        goto done;
+    }
+
     if (!nvKms->exportMemory(nv_dev->pDevice,
                              nv_nvkms_memory->base.pMemory,
                              p->nvkms_params_ptr,
