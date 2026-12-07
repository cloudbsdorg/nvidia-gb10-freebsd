--- nvidia-drm/nvidia-drm-priv.h.orig
+++ nvidia-drm/nvidia-drm-priv.h
@@ -147,6 +147,16 @@
     NvBool subOwnershipGranted;
     NvBool hasFramebufferConsole;
 
+    /*
+     * CloudBSD (Track #2375): NVKMS modeset ownership follows the seat.  The
+     * first display write the seat allows to a DRM master takes it, a revoke
+     * of the grant or the drop of master gives it up; cbsdOwnLock guards the
+     * flag and the calls that change the ownership (lock order: cbsdOwnLock,
+     * then the modeset locks).
+     */
+    struct mutex cbsdOwnLock;
+    NvBool cbsdOwnsModeset;
+
     struct drm_property *nv_out_fence_property;
     struct drm_property *nv_input_colorspace_property;
 
