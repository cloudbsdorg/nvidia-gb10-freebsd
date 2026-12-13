--- nvidia-drm/nvidia-drm-os-interface.c.orig
+++ nvidia-drm/nvidia-drm-os-interface.c
@@ -32,7 +32,11 @@
 #include <linux/sched.h>
 #include <linux/device.h>
 
-#if defined(NVCPU_AARCH64)
+/*
+ * NVIDIA builds this file for FreeBSD on x86_64 only; linuxkpi has no
+ * asm/page.h, and PAGE_KERNEL comes from linux/vmalloc.h there.
+ */
+#if defined(NVCPU_AARCH64) && defined(NV_LINUX)
 #include <asm/page.h>
 #endif
 
