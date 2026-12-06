--- nvidia-modeset/nvidia-modeset-os-interface.h.orig
+++ nvidia-modeset/nvidia-modeset-os-interface.h
@@ -156,7 +156,7 @@
 int    nvkms_snprintf   (char *str,
                          size_t size,
                          const char *format, ...)
-    __attribute__((format (printf, 3, 4)));
+    __attribute__((format (__printf__, 3, 4)));
 
 int    nvkms_vsnprintf  (char *str,
                          size_t size,
@@ -380,6 +380,20 @@
                          NvU32 current_brightness);
 
 void nvkms_unregister_backlight(struct nvkms_backlight_device *nvkms_bd);
+
+/*!
+ * CloudBSD (Track #2375): may this client take modeset ownership?
+ *
+ * The display belongs to the seat: the seat daemon (root) owns it, and a
+ * user-space client may take it only while the seat daemon has granted it
+ * to that credential.  The OS layer owns the policy and answers here; the
+ * grab path asks before it changes anything, so a client that may not have
+ * the display cannot make the console owner give it up either.
+ *
+ * isKernelClient is set for the kernel-space clients (the console owner of
+ * Track #2448 and the native DRM module), which are always allowed.
+ */
+NvBool nvkms_cbsd_modeset_grab_allowed(NvBool isKernelClient);
 
 #endif /* _NVIDIA_MODESET_OS_INTERFACE_H_ */
 
