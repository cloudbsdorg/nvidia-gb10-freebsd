--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -114,7 +114,21 @@
 
     nv->interrupt_line = rman_get_start(sc->irq);
 
+#if defined(__amd64__) || defined(__i386__)
     nv->primary_vga = vga_pci_is_boot_display(dev);
+#else
+    /*
+     * "Primary VGA" means a legacy VGA adapter whose video BIOS RM may call
+     * through its x86 emulator.  There is no such thing off x86: Linux sets
+     * the flag only from IORESOURCE_ROM_SHADOW, which only x86 sets.  Up to
+     * 595 RM recomputed the flag itself and cleared it on GB10; from 620 it
+     * takes our value, so a GB10 that is the EFI boot display trips
+     * NV_ASSERT(!NV_PRIMARY_VGA(nv)) in RmInitX86Emu() (osinit.c) and turns
+     * on the VBIOS console paths in unix_console.c.  The EFI framebuffer is
+     * reported separately (rm_get_uefi_console_status()).
+     */
+    nv->primary_vga = NV_FALSE;
+#endif
 
     return 0;
 }
