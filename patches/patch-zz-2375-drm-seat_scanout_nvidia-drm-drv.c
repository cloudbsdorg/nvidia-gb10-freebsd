--- nvidia-drm/nvidia-drm-drv.c.orig
+++ nvidia-drm/nvidia-drm-drv.c
@@ -1827,6 +1827,61 @@
 #else
     mutex_unlock(&dev->mode_config.mutex);
 #endif
+}
+
+/*
+ * CloudBSD (Track #2375): two requests the seat gates by what they carry.
+ *
+ * GETCONNECTOR with count_modes zero, from the DRM master, is a forced probe
+ * of the connector: it talks to the display, and a master whose grant was
+ * revoked still gets it.  It is a display write.  (The same request from a
+ * file that is not master only counts, and an ordinary enumeration with a
+ * count is a read of the topology: neither is gated.)
+ *
+ * RMFB of a framebuffer that shows a scanned-out buffer takes the picture
+ * from the session: a caller the seat refuses may not do it.  Giving up its
+ * own framebuffer stays free.
+ */
+static bool nv_drm_cbsd_argument_refuses(struct drm_device *dev,
+                                         struct drm_file *file_priv,
+                                         unsigned int cmd,
+                                         unsigned long arg)
+{
+    if (nv_drm_seat_is_probe(cmd)) {
+        struct drm_mode_get_connector conn;
+
+        if (copy_from_user(&conn, (void __user *)arg, sizeof(conn)) != 0) {
+            return false;   /* the core fails it */
+        }
+        return nv_drm_seat_probe_refuses(nvKms, cmd, conn.count_modes,
+                                         nv_drm_cbsd_file_is_master(file_priv));
+    }
+
+    if (nv_drm_seat_is_rmfb(cmd)) {
+        struct drm_framebuffer *fb;
+        __u32 id;
+        bool refused = false;
+        int i;
+
+        if (copy_from_user(&id, (void __user *)arg, sizeof(id)) != 0) {
+            return false;
+        }
+        fb = drm_framebuffer_lookup(dev, file_priv, id);
+        if (fb == NULL) {
+            return false;
+        }
+        for (i = 0; i < fb->format->num_planes; i++) {
+            if (fb->obj[i] != NULL &&
+                nv_drm_seat_scanout_refuses(
+                    nvKms, to_nv_gem_object(fb->obj[i])->cbsdScanout)) {
+                refused = true;
+            }
+        }
+        drm_framebuffer_put(fb);
+        return refused;
+    }
+
+    return false;
 }
 
 /*
@@ -1853,6 +1908,11 @@
         return -EPERM;
     }
 
+    /* Requests the seat gates by what they carry (a forced probe, RMFB). */
+    if (nv_drm_cbsd_argument_refuses(dev, file_priv, cmd, arg)) {
+        return -EPERM;
+    }
+
     /* The seat allowed it: a master that changes the display takes it. */
     nv_drm_cbsd_take_display(dev, file_priv, cmd);
 
@@ -2051,7 +2111,7 @@
 #endif
 
 #if defined(NV_DRM_DRIVER_HAS_GEM_PRIME_CALLBACKS)
-    .gem_prime_export       = drm_gem_prime_export,
+    .gem_prime_export       = nv_drm_gem_prime_export,
     .gem_prime_get_sg_table = nv_drm_gem_prime_get_sg_table,
     .gem_prime_vmap         = nv_drm_gem_prime_vmap,
     .gem_prime_vunmap       = nv_drm_gem_prime_vunmap,
