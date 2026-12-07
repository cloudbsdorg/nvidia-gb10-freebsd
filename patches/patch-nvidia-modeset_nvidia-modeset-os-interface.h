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
@@ -380,6 +380,86 @@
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
+
+/*!
+ * CloudBSD (Track #2375): may this client change what the screen shows?
+ *
+ * Six commands of the core write the display without taking modeset
+ * ownership: the cursor image and position, the attributes of a dpy
+ * (power, backlight, colour), the position of a layer, a vblank sync
+ * object and the VRR semaphore.  Each asks here before it looks anything up
+ * or touches the hardware.  The answer is the seat grant, the same rule as
+ * the grab hook: root (the seat daemon) and the credential the seat daemon
+ * granted the display to may, a caller inside a jail never does, and a
+ * kernel-space client always may.  A refusal reaches the caller as EPERM
+ * with no state changed.
+ */
+NvBool nvkms_cbsd_display_write_allowed(NvBool isKernelClient);
+
+/*!
+ * CloudBSD (Track #2375): the operations the seat is asked about.
+ *
+ * The first two are asked by the core itself (the grab path and the display
+ * write commands, through the hooks above).  The others are asked by the
+ * native DRM module for its user-space callers, through the KAPI member
+ * cbsdSeatAllowed, which maps its own operations onto these.  The numbers
+ * cross the module boundary, so the order is part of the interface; the
+ * OS layer keeps one word per operation for its log.
+ */
+enum NvKmsCbsdSeatOp {
+    NV_SEAT_OP_GRAB,
+    NV_SEAT_OP_DISPLAY_WRITE,
+    NV_SEAT_OP_DRM_MASTER,
+    NV_SEAT_OP_DRM_DISPLAY_WRITE,
+    NV_SEAT_OP_DRM_DELEGATE,
+    NV_SEAT_OP_DRM_SCANOUT_READ,
+    NV_SEAT_OP_COUNT,
+    /* The first operation a DRM caller asks; the log says "through DRM". */
+    NV_SEAT_OP_FIRST_DRM = NV_SEAT_OP_DRM_MASTER
+};
 
+/*!
+ * CloudBSD (Track #2375): may the user-space caller behind the DRM module
+ * do this?  The credential judged is the one of the calling thread, never
+ * a kernel client's: the DRM module is a kernel client of the core, and
+ * the caller of its ioctl is not.  An operation at or above
+ * NV_SEAT_OP_COUNT is refused.
+ */
+NvBool nvkms_cbsd_seat_allowed(NvU32 op);
+
+/*!
+ * CloudBSD (Track #2375): register, or with a NULL callback remove, a
+ * watcher of the seat grant.  The OS layer calls revoked(data, epoch) once each
+ * time the seat daemon revokes the grant, from the revoking thread with the
+ * seat-watch lock held shared (the callback must not register or remove);
+ * removal returns only when no call of that entry is running.
+ * The KAPI member cbsdSeatWatch maps onto this.  NV_FALSE when the
+ * registry is full, an entry with this data exists already or nothing was
+ * registered with data.
+ */
+NvBool nvkms_cbsd_seat_watch(void (*revoked)(void *data, NvU32 epoch),
+                            void *data);
+
+/*!
+ * CloudBSD (Track #2375): the epoch of the seat grant: it moves on every
+ * grant and every revoke, and the revoke notice carries the epoch of the
+ * revoke.
+ */
+NvU32 nvkms_cbsd_seat_epoch(void);
+
 #endif /* _NVIDIA_MODESET_OS_INTERFACE_H_ */
 
