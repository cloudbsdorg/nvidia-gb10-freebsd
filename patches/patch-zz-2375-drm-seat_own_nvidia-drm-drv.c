--- nvidia-drm/nvidia-drm-drv.c.orig
+++ nvidia-drm/nvidia-drm-drv.c
@@ -104,6 +104,10 @@
                                             NvU32 dpyId);
 static int nv_drm_revoke_sub_ownership(struct drm_device *dev);
 
+/* CloudBSD (Track #2375): the seat revoke notice and the ownership release. */
+static void nv_drm_cbsd_seat_revoked(void *data, NvU32 epoch);
+static void nv_drm_cbsd_release_ownership(struct nv_drm_device *nv_dev);
+
 static DEFINE_MUTEX(dev_list_mutex);
 static struct nv_drm_device *dev_list = NULL;
 
@@ -845,6 +849,18 @@
     init_waitqueue_head(&nv_dev->flip_event_wq);
 
     mutex_unlock(&nv_dev->lock);
+
+    /*
+     * CloudBSD (Track #2375): be told when the seat grant is revoked, so the
+     * display is given up at once.  Registered for the life of the device,
+     * whether or not it holds the display yet; a device that cannot be told
+     * could outlive the grant, so it does not load.
+     */
+    if (nvKms->cbsdSeatWatch == NULL ||
+        !nvKms->cbsdSeatWatch(nv_drm_cbsd_seat_revoked, nv_dev)) {
+        NV_DRM_DEV_LOG_ERR(nv_dev, "Failed to register for seat revokes");
+        return -ENOSPC;
+    }
 
     return 0;
 }
@@ -870,6 +886,16 @@
     }
 #endif
 
+    /*
+     * CloudBSD (Track #2375): no more revoke notices (this returns only when
+     * none is running), and the display is given up if this device still
+     * holds it.
+     */
+    if (nvKms->cbsdSeatWatch != NULL) {
+        nvKms->cbsdSeatWatch(NULL, nv_dev);
+    }
+    nv_drm_cbsd_release_ownership(nv_dev);
+
     cancel_delayed_work_sync(&nv_dev->hotplug_event_work);
     mutex_lock(&nv_dev->lock);
 
@@ -901,20 +927,161 @@
     nvKms->freeDevice(pDevice);
 }
 
-static int __nv_drm_master_set(struct drm_device *dev,
-                               struct drm_file *file_priv, bool from_open)
+/*
+ * CloudBSD (Track #2375): NVKMS modeset ownership follows the seat, not DRM
+ * master.
+ *
+ * DRM master only says which file may change the modeset state; the seat
+ * grant says whose display it is.  A master that the seat has not granted
+ * must not take the display from the console, and a controller (seatd,
+ * logind) that issues SET_MASTER for a compositor must not take it for an
+ * ungranted user.  So master_set takes nothing: the first display write
+ * (or delegation) the seat allows to a file that is DRM master takes the
+ * ownership, and a revoke of the grant gives it up at once.
+ *
+ * cbsdOwnLock guards cbsdOwnsModeset and the calls that change the
+ * ownership.  Lock order: cbsdOwnLock, then the modeset locks.  Nothing
+ * that holds a modeset lock takes cbsdOwnLock.
+ */
+
+/* Is this file the one that may change the modeset state? */
+static bool nv_drm_cbsd_file_is_master(struct drm_file *file_priv)
 {
-    struct nv_drm_device *nv_dev = to_nv_device(dev);
+#if defined(NV_DRM_IS_CURRENT_MASTER_PRESENT)
+    return drm_is_current_master(file_priv);
+#else
+    /* No way to ask: the seat check that came first is the only gate. */
+    return true;
+#endif
+}
+
+/* Give the display up: blank it, then release ownership.  Lock held. */
+static void nv_drm_cbsd_release_locked(struct nv_drm_device *nv_dev)
+{
+    struct drm_device *dev = nv_dev->dev;
+    int err;
 
+    if (!nv_dev->cbsdOwnsModeset) {
+        return;
+    }
+
     /*
-     * If this device is driving a framebuffer, then nvidia-drm already has
-     * modeset ownership. Otherwise, grab ownership now.
+     * After dropping nvkms modeset ownership, it is not guaranteed that drm
+     * and nvkms modeset state will remain in sync.  Therefore, disable all
+     * outputs and crtcs before dropping nvkms modeset ownership.
      */
-    if (!nv_dev->hasFramebufferConsole &&
-        !nvKms->grabOwnership(nv_dev->pDevice)) {
-        return -EINVAL;
+    drm_modeset_lock_all(dev);
+
+    if ((err = nv_drm_atomic_helper_disable_all(
+            dev,
+            dev->mode_config.acquire_ctx)) != 0) {
+
+        NV_DRM_DEV_LOG_ERR(
+            nv_dev,
+            "nv_drm_atomic_helper_disable_all failed with error code %d !",
+            err);
     }
 
+    drm_modeset_unlock_all(dev);
+
+    nvKms->releaseOwnership(nv_dev->pDevice);
+    nv_dev->cbsdOwnsModeset = NV_FALSE;
+}
+
+static void nv_drm_cbsd_release_ownership(struct nv_drm_device *nv_dev)
+{
+    mutex_lock(&nv_dev->cbsdOwnLock);
+    nv_drm_cbsd_release_locked(nv_dev);
+    mutex_unlock(&nv_dev->cbsdOwnLock);
+}
+
+/*
+ * Take the display for the caller of the ioctl in progress.  The seat is
+ * asked for the master operation first (the log says "grab"), and asked
+ * again after the grab: a revoke that ran between the first answer and the
+ * grab found nothing to release, and this second answer gives it back.  A
+ * revoke after the grab finds the flag and releases it.
+ */
+static void nv_drm_cbsd_grab_ownership(struct nv_drm_device *nv_dev)
+{
+    if (!nvKms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_MASTER)) {
+        return;
+    }
+
+    mutex_lock(&nv_dev->cbsdOwnLock);
+
+    if (!nv_dev->cbsdOwnsModeset) {
+        if (nvKms->grabOwnership(nv_dev->pDevice)) {
+            nv_dev->cbsdOwnsModeset = NV_TRUE;
+            nv_dev->cbsdOwnEpoch = nvKms->cbsdSeatEpoch();
+            if (!nvKms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_MASTER)) {
+                nv_drm_cbsd_release_locked(nv_dev);
+            }
+        } else {
+            NV_DRM_DEV_LOG_ERR(nv_dev, "Failed to grab modeset ownership");
+        }
+    }
+
+    mutex_unlock(&nv_dev->cbsdOwnLock);
+}
+
+/*
+ * The seat daemon revoked the grant (called by nvidia-modeset.ko from the
+ * revoking thread): give the display up at once, so the console or the next
+ * session can take it.  DRM master is not ours to drop; the old session's
+ * next display write is -EPERM.
+ *
+ * The notice carries the epoch of its revoke.  The display was taken at the
+ * epoch recorded in cbsdOwnEpoch (read right after the grab); a notice whose
+ * epoch is not greater is about an earlier grant and the display it finds is
+ * a later session's: it is left alone.
+ */
+static void nv_drm_cbsd_seat_revoked(void *data, NvU32 epoch)
+{
+    struct nv_drm_device *nv_dev = data;
+
+    mutex_lock(&nv_dev->cbsdOwnLock);
+    if (nv_dev->cbsdOwnsModeset && nv_dev->cbsdOwnEpoch < epoch) {
+        nv_drm_revoke_sub_ownership(nv_dev->dev);
+        nv_drm_cbsd_release_locked(nv_dev);
+    }
+    mutex_unlock(&nv_dev->cbsdOwnLock);
+}
+
+/*
+ * The seat allowed this ioctl (nv_drm_ioctl asked first): when it is a
+ * command that changes the display, the file is DRM master and the display
+ * is not ours yet, take it.
+ */
+static void nv_drm_cbsd_take_display(struct drm_device *dev,
+                                     struct drm_file *file_priv,
+                                     unsigned int cmd)
+{
+    struct nv_drm_device *nv_dev = to_nv_device(dev);
+    enum NvKmsKapiCbsdSeatOp op;
+
+    if (!nv_drm_seat_gated(cmd, &op) || !nv_drm_seat_takes_display(op)) {
+        return;
+    }
+
+    if (nv_dev->pDevice == NULL || nv_dev->hasFramebufferConsole ||
+        !nv_drm_cbsd_file_is_master(file_priv)) {
+        return;
+    }
+
+    nv_drm_cbsd_grab_ownership(nv_dev);
+}
+
+static int __nv_drm_master_set(struct drm_device *dev,
+                               struct drm_file *file_priv, bool from_open)
+{
+    /*
+     * CloudBSD (Track #2375): becoming DRM master takes no modeset ownership.
+     * A controller may issue this for a compositor whose user the seat has
+     * not granted the display to; the first display write the seat allows
+     * takes it (nv_drm_cbsd_take_display).  If this device is driving a
+     * framebuffer, then nvidia-drm already has modeset ownership.
+     */
     return 0;
 }
 
@@ -993,33 +1160,13 @@
     nv_drm_revoke_sub_ownership(dev);
 
     if (!nv_dev->hasFramebufferConsole) {
-        int err;
-
         /*
-         * After dropping nvkms modeset onwership, it is not guaranteed that drm
-         * and nvkms modeset state will remain in sync.  Therefore, disable all
-         * outputs and crtcs before dropping nvkms modeset ownership.
-         *
-         * First disable all active outputs atomically and then disable each
-         * crtc one by one, there is not helper function available to disable
-         * all crtcs atomically.
+         * CloudBSD (Track #2375): the display is given up only when this
+         * module took it for a granted session.  A master that never had
+         * the display, or whose grant was revoked already, has nothing to
+         * disable and nothing to release.
          */
-
-        drm_modeset_lock_all(dev);
-
-        if ((err = nv_drm_atomic_helper_disable_all(
-                dev,
-                dev->mode_config.acquire_ctx)) != 0) {
-
-            NV_DRM_DEV_LOG_ERR(
-                nv_dev,
-                "nv_drm_atomic_helper_disable_all failed with error code %d !",
-                err);
-        }
-
-        drm_modeset_unlock_all(dev);
-
-        nvKms->releaseOwnership(nv_dev->pDevice);
+        nv_drm_cbsd_release_ownership(nv_dev);
     } else {
         int err = nv_drm_reset_input_colorspace(dev);
         if (err != 0) {
@@ -1716,6 +1863,9 @@
         return -EPERM;
     }
 
+    /* The seat allowed it: a master that changes the display takes it. */
+    nv_drm_cbsd_take_display(dev, file_priv, cmd);
+
     if (cmd == DRM_IOCTL_MODE_REVOKE_LEASE) {
         // Save the revoked objects before revoking.
         nv_drm_get_revoked_objects(dev, file_priv, cmd, arg, &objects,
@@ -2003,6 +2153,7 @@
     nv_dev->gpu_mig_device = gpu_info->migDevice;
 
     mutex_init(&nv_dev->lock);
+    mutex_init(&nv_dev->cbsdOwnLock);
 
     /* Allocate DRM device */
 
