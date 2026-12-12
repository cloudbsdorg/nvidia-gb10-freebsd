--- nvidia-modeset/nvidia-modeset-freebsd.c.orig
+++ nvidia-modeset/nvidia-modeset-freebsd.c
@@ -37,4 +37,5 @@
 #include "nv-modeset-interface.h"
 #include "nv-kthread-q.h"
+#include "nv_version_sysctl.h"
 
 #include "nv-retpoline.h"
@@ -55,4 +56,11 @@
     #include "machine/../linux32/linux.h"
     #include "machine/../linux32/linux32_proto.h"
+  #elif defined(NVCPU_AARCH64)
+    /*
+     * arm64 has a native (64-bit) Linuxulator and no linux32: the Linux
+     * types and struct linux_ioctl_args come from arm64/linux.
+     */
+    #include <arm64/linux/linux.h>
+    #include <arm64/linux/linux_proto.h>
   #endif
   #include <compat/linux/linux_ioctl.h>
@@ -1349,4 +1357,5 @@
         nvkms_linux_compat_load();
 
+        nv_version_sysctl_modeset_init(NV_VERSION_STRING);
         return 0;
 
@@ -1432,4 +1441,5 @@
 
         nvkms_free_rm();
+        nv_version_sysctl_modeset_exit();
         return 0;
 
@@ -1452,5 +1462,6 @@
                SI_ORDER_ANY);               /* initialization order */
 
-MODULE_VERSION(nvidia_modeset, 1);
+/* 2: getSystemMemoryHandleFromPageArray; 3: setConsoleOwner */
+MODULE_VERSION(nvidia_modeset, 3);
 
 MODULE_DEPEND(nvidia_modeset,               /* module name */
@@ -1459,8 +1470,15 @@
 
 #if defined(NVKMS_SUPPORT_LINUX_COMPAT)
+#if defined(NVCPU_AARCH64)
 MODULE_DEPEND(nvidia_modeset,               /* module name */
+              linux64elf,                   /* arm64's 64-bit Linuxulator */
+              1, 1, 1);                     /* vmin, vpref, vmax */
+#else
+MODULE_DEPEND(nvidia_modeset,               /* module name */
               linux,                        /* prerequisite module */
               1, 1, 1);                     /* vmin, vpref, vmax */
-#if defined(NVCPU_X86_64)
+#endif
+/* the kernel linker resolves only from a module's own dependencies */
+#if defined(NVCPU_X86_64) || defined(NVCPU_AARCH64)
 MODULE_DEPEND(nvidia_modeset,               /* module name */
               linux_common,                 /* prerequisite module */
