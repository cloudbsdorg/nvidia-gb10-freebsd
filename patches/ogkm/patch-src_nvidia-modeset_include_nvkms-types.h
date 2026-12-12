--- src/nvidia-modeset/include/nvkms-types.h.orig
+++ src/nvidia-modeset/include/nvkms-types.h
@@ -1032,6 +1032,12 @@ typedef struct _NVEvoDevRec {
      */
     const struct NvKmsPerOpenDev *modesetOwner;
 
+    /* CloudBSD (Track #2448): the kernel console owner and its callbacks. */
+    struct NvKmsPerOpenDev *cbsdConsoleOwner;
+    void (*cbsdConsoleYield)(void *);
+    void (*cbsdConsoleReclaim)(void *);
+    void *cbsdConsoleArg;
+
     /*!
      * Indicates whether modeset ownership or sub-ownership has changed since
      * last modeset.
