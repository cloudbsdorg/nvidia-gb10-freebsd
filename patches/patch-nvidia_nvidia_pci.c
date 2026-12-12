--- nvidia/nvidia_pci.c.orig
+++ nvidia/nvidia_pci.c
@@ -368,11 +368,20 @@ DRIVER_MODULE(nvidia, vgapci, nvidia_pci_driver, nvidia_devclass, nvidia_modeven
 MODULE_VERSION(nvidia, 1);
 
 MODULE_DEPEND(nvidia, mem, 1, 1, 1);
+/* the io(4) device exists only on x86 */
+#if defined(__amd64__) || defined(__i386__)
 MODULE_DEPEND(nvidia, io, 1, 1, 1);
+#endif
 
 #ifdef NV_SUPPORT_LINUX_COMPAT /* (COMPAT_LINUX || COMPAT_LINUX32) */
+#if defined(__aarch64__)
+MODULE_DEPEND(nvidia, linux64elf, 1, 1, 1);	/* arm64's 64-bit Linuxulator */
+#else
 MODULE_DEPEND(nvidia, linux, 1, 1, 1);
-#if defined(NVCPU_X86_64)
+#endif
+/* nvidia.ko calls linux_common's symbols directly: the kernel linker
+ * only resolves from a module's own dependencies, not theirs. */
+#if defined(NVCPU_X86_64) || defined(__aarch64__)
 MODULE_DEPEND(nvidia, linux_common, 1, 1, 1);
 #endif
 #endif
