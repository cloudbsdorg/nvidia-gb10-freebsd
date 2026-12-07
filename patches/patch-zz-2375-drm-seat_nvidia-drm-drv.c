--- nvidia-drm/nvidia-drm-drv.c.orig
+++ nvidia-drm/nvidia-drm-drv.c
@@ -95,6 +95,9 @@
 #include <drm/drm_gem.h>
 #include <drm/drm_auth.h>
 #include <drm/drm_atomic_helper.h>
+
+/* CloudBSD (Track #2375): the DRM ioctls that need the seat grant. */
+#include "nv_drm_seat.h"
 
 static int nv_drm_revoke_modeset_permission(struct drm_device *dev,
                                             struct drm_file *filep,
@@ -1703,6 +1706,16 @@
     int *objects = NULL;
     int objects_count = 0;
 
+    /*
+     * CloudBSD (Track #2375): nvidia-drm.ko is a kernel client of NVKMS, so
+     * the core never sees the user behind this ioctl.  A command that
+     * changes what the screen shows asks the seat about the calling thread
+     * first, and a refusal is -EPERM before drm_ioctl() looks at it.
+     */
+    if (nv_drm_seat_refuses(nvKms, cmd)) {
+        return -EPERM;
+    }
+
     if (cmd == DRM_IOCTL_MODE_REVOKE_LEASE) {
         // Save the revoked objects before revoking.
         nv_drm_get_revoked_objects(dev, file_priv, cmd, arg, &objects,
