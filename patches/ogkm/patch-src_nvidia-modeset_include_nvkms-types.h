--- src/nvidia-modeset/include/nvkms-types.h.orig
+++ src/nvidia-modeset/include/nvkms-types.h
@@ -1051,6 +1051,12 @@ typedef struct _NVEvoDevRec {
      * NVKMS_IOCTL_GRAB_OWNERSHIP.
      */
     const struct NvKmsPerOpenDev *modesetOwner;
+
+    /* CloudBSD (Track #2448): the kernel console owner and its callbacks. */
+    struct NvKmsPerOpenDev *cbsdConsoleOwner;
+    void (*cbsdConsoleYield)(void *);
+    void (*cbsdConsoleReclaim)(void *);
+    void *cbsdConsoleArg;
 
     /*!
      * Indicates whether modeset ownership or sub-ownership has changed since
