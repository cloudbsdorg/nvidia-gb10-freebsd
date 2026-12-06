--- nvidia-modeset/nvkms-ioctl.h.orig
+++ nvidia-modeset/nvkms-ioctl.h
@@ -46,2 +46,29 @@
 
+/*
+ * CloudBSD (Track #2375): the seat control ioctl.  The display belongs to
+ * the seat: the seat daemon (root) opens /dev/nvidia-modeset, keeps it open
+ * and stays the owner of the display.  It grants the display to the session
+ * user with this ioctl and revokes the grant when the session ends; it
+ * never gives the node to anybody else.  A user-space client may take
+ * modeset ownership only while the grant names its credential.
+ *
+ * This is the only way to change the policy, and only the seat daemon may
+ * use it: the OS layer refuses the ioctl for anybody else.
+ */
+#define NVKMS_IOCTL_CBSD_SEAT_CMD 1
+
+/* The operation. */
+#define NVKMS_CBSD_SEAT_GRANT   1
+#define NVKMS_CBSD_SEAT_REVOKE  2
+
+/* Set in flags when the gid names a group to grant the display to as well. */
+#define NVKMS_CBSD_SEAT_HAS_GID 0x00000001
+
+struct NvKmsCbsdSeatParams {
+    NvU32 op;
+    NvU32 uid;
+    NvU32 gid;
+    NvU32 flags;
+};
+
 #define NVKMS_IOCTL_IOWR \
@@ -48,2 +75,5 @@
     _IOWR(NVKMS_IOCTL_MAGIC, NVKMS_IOCTL_CMD, struct NvKmsIoctlParams)
+
+#define NVKMS_IOCTL_CBSD_SEAT \
+    _IOWR(NVKMS_IOCTL_MAGIC, NVKMS_IOCTL_CBSD_SEAT_CMD, struct NvKmsCbsdSeatParams)
 
