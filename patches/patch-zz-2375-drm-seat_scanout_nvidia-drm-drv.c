--- nvidia-drm/nvidia-drm-drv.c.orig
+++ nvidia-drm/nvidia-drm-drv.c
@@ -1830,6 +1830,61 @@
 }
 
 /*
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
+}
+
+/*
  * Wrapper around drm_ioctl to hook in to upstream ioctl.
  *
  * Currently used to add additional handling to REVOKE_LEASE.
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
 
@@ -1876,6 +1936,37 @@
     return retcode;
 }
 
+#if defined(CONFIG_COMPAT)
+/*
+ * CloudBSD (Track #2375): the 32-bit entry.  The LinuxKPI calls compat_ioctl
+ * for a 32-bit process, and drm_compat_ioctl() goes straight to the core: it
+ * must meet the same seat gates and take the display the same way, or a
+ * caller the seat refuses would skip every gate and a granted 32-bit master
+ * would never take the display.  The command numbers match by group and
+ * number, so the gate table serves both.
+ */
+static long nv_drm_compat_ioctl(struct file *filp, unsigned int cmd,
+                                unsigned long arg)
+{
+    struct drm_file *file_priv = filp->private_data;
+    struct drm_device *dev = file_priv->minor->dev;
+
+    if (nv_drm_seat_refuses(nvKms, cmd)) {
+        return -EPERM;
+    }
+
+    /* Requests the seat gates by what they carry (a forced probe, RMFB). */
+    if (nv_drm_cbsd_argument_refuses(dev, file_priv, cmd, arg)) {
+        return -EPERM;
+    }
+
+    /* The seat allowed it: a master that changes the display takes it. */
+    nv_drm_cbsd_take_display(dev, file_priv, cmd);
+
+    return drm_compat_ioctl(filp, cmd, arg);
+}
+#endif
+
 static int nv_drm_load_noop(struct drm_device *dev, unsigned long flags)
 {
     return 0;
@@ -1888,7 +1979,7 @@
     .release        = drm_release,
     .unlocked_ioctl = nv_drm_ioctl,
 #if defined(CONFIG_COMPAT)
-    .compat_ioctl   = drm_compat_ioctl,
+    .compat_ioctl   = nv_drm_compat_ioctl,
 #endif
 
     .mmap           = nv_drm_mmap,
@@ -2051,7 +2142,7 @@
 #endif
 
 #if defined(NV_DRM_DRIVER_HAS_GEM_PRIME_CALLBACKS)
-    .gem_prime_export       = drm_gem_prime_export,
+    .gem_prime_export       = nv_drm_gem_prime_export,
     .gem_prime_get_sg_table = nv_drm_gem_prime_get_sg_table,
     .gem_prime_vmap         = nv_drm_gem_prime_vmap,
     .gem_prime_vunmap       = nv_drm_gem_prime_vunmap,
