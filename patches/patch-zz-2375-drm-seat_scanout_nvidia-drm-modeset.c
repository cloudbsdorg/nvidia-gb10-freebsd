--- nvidia-drm/nvidia-drm-modeset.c.orig
+++ nvidia-drm/nvidia-drm-modeset.c
@@ -25,6 +25,7 @@
 #if defined(NV_DRM_AVAILABLE)
 
 #include "nvidia-drm-priv.h"
+#include "nvidia-drm-gem.h"
 #include "nvidia-drm-modeset.h"
 #include "nvidia-drm-crtc.h"
 #include "nvidia-drm-os-interface.h"
@@ -38,6 +39,7 @@
 #include <drm/drm_atomic.h>
 #include <drm/drm_atomic_helper.h>
 #include <drm/drm_crtc.h>
+#include <drm/drm_framebuffer.h>
 
 #if defined(NV_LINUX_NVHOST_H_PRESENT) && defined(CONFIG_TEGRA_GRHOST)
 #include <linux/nvhost.h>
@@ -596,6 +598,36 @@
     nv_drm_free(nv_flip);
 }
 
+/*
+ * CloudBSD (Track #2375): mark every buffer of every framebuffer of every
+ * new plane state as scanned out.  The mark is sticky (see cbsdScanout in
+ * nvidia-drm-gem.h) and is set before the configuration is applied, so a
+ * buffer is protected from the moment it can be seen.  It works on the DRM
+ * objects of the framebuffer (fb->obj[i], every plane of the format), not on
+ * the memory below them.
+ */
+static void nv_drm_cbsd_mark_scanout(nv_drm_atomic_state_base_t *state)
+{
+    struct drm_plane *plane;
+    struct drm_plane_state *plane_state;
+    int i;
+
+    for_each_new_plane_in_state(state, plane, plane_state, i) {
+        struct drm_framebuffer *fb = plane_state->fb;
+        int j;
+
+        if (fb == NULL) {
+            continue;
+        }
+
+        for (j = 0; j < fb->format->num_planes; j++) {
+            if (fb->obj[j] != NULL) {
+                to_nv_gem_object(fb->obj[j])->cbsdScanout = NV_TRUE;
+            }
+        }
+    }
+}
+
 int nv_drm_atomic_commit(struct drm_device *dev,
                          nv_drm_atomic_state_base_t *state,
                          bool nonblock)
@@ -696,6 +728,9 @@
      * expected.
      */
 
+    /* CloudBSD (Track #2375): what is about to be shown is marked first. */
+    nv_drm_cbsd_mark_scanout(state);
+
     ret = drm_atomic_helper_swap_state(state, false /* stall */);
     if (WARN_ON(ret != 0)) {
         return ret;
