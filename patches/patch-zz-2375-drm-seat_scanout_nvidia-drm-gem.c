--- nvidia-drm/nvidia-drm-gem.c.orig
+++ nvidia-drm/nvidia-drm-gem.c
@@ -93,14 +93,50 @@
 }
 #endif
 
+/*
+ * CloudBSD (Track #2375): a PRIME export of a scanned-out buffer is a read
+ * of the session's screen.  It asks the seat first; every other buffer goes
+ * through the stock export.
+ */
+struct dma_buf *nv_drm_gem_prime_export(struct drm_gem_object *gem, int flags)
+{
+    if (nv_drm_seat_scanout_refuses(nvKms,
+                                    to_nv_gem_object(gem)->cbsdScanout)) {
+        return ERR_PTR(-EPERM);
+    }
+
+    return drm_gem_prime_export(gem, flags);
+}
+
+#if defined(NV_DRM_GEM_OBJECT_FUNCS_HAS_OPEN)
+/*
+ * CloudBSD (Track #2375): the core calls this whenever it makes a handle
+ * for an object in a file (GETFB, GEM_OPEN, PRIME import).  A handle to a
+ * scanned-out buffer goes only to a caller the seat allows; the egress gates
+ * (mmap, export) hold when the member is absent.
+ */
+static int nv_drm_gem_cbsd_open(struct drm_gem_object *gem,
+                                struct drm_file *file)
+{
+    if (nv_drm_seat_scanout_refuses(nvKms,
+                                    to_nv_gem_object(gem)->cbsdScanout)) {
+        return -EPERM;
+    }
+    return 0;
+}
+#endif
+
 #if !defined(NV_DRM_DRIVER_HAS_GEM_FREE_OBJECT) || \
     !defined(NV_DRM_DRIVER_HAS_GEM_PRIME_CALLBACKS)
 static struct drm_gem_object_funcs nv_drm_gem_funcs = {
     .free = nv_drm_gem_free,
+#if defined(NV_DRM_GEM_OBJECT_FUNCS_HAS_OPEN)
+    .open = nv_drm_gem_cbsd_open,
+#endif
     .get_sg_table = nv_drm_gem_prime_get_sg_table,
 
 #if !defined(NV_DRM_DRIVER_HAS_GEM_PRIME_CALLBACKS)
-    .export  = drm_gem_prime_export,
+    .export  = nv_drm_gem_prime_export,
 #if defined(NV_DRM_GEM_OBJECT_VMAP_HAS_MAP_ARG)
     .vmap    = nv_drm_gem_vmap,
     .vunmap  = nv_drm_gem_vunmap,
@@ -299,6 +335,15 @@
     }
 #endif
 
+    /*
+     * CloudBSD (Track #2375): mapping a scanned-out buffer reads, and can
+     * write, the session's screen.
+     */
+    if (nv_drm_seat_scanout_refuses(nvKms, nv_gem->cbsdScanout)) {
+        ret = -EPERM;
+        goto done;
+    }
+
     ret = nv_gem->ops->mmap(nv_gem, vma);
 
 done:
