--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -18,6 +18,7 @@
 #include "nv-caps.h"
 #include "nv-firmware.h"
 #include "nv-uvm-interface.h"	/* UVM top half, suspend/resume hooks (gb10) */
+#include "nvga_glue.h"		/* GPU access check, wired memory accounting (gb10) */
 #include "gb10_pageimport.h"	/* cross-GPU import core, docs/PRIME-IMPORT.md */
 
 #include <sys/consio.h>
@@ -496,6 +497,45 @@
             nvffp->num_attached_gpus = num_arg_gpus;
 
             status = 0;
+
+            /*
+             * Track #2374: the caller may attach only the GPUs it may use.
+             * The check runs before any GPU is opened, so the RM never sees
+             * a GPU the caller has no right to, and a refused attach leaves
+             * nothing open.
+             */
+            for (i = 0; i < nvffp->num_attached_gpus; i++)
+            {
+                if (nvffp->attached_gpus[i] == 0)
+                {
+                    continue;
+                }
+
+                status = nvga_check_attach(nvffp->attached_gpus[i], nvffp);
+                if (status != 0)
+                {
+                    /*
+                     * The error is the reason: EACCES for a caller outside
+                     * the group of the nodes, EPERM for a jail that was
+                     * not granted the GPU, ENODEV for a GPU that is not
+                     * there.  The GPUs checked before this one are given
+                     * back: a refused attach leaves no client behind.
+                     */
+                    while (i--)
+                    {
+                        if (nvffp->attached_gpus[i] != 0)
+                            nvga_client_forget(nvffp->attached_gpus[i], nvffp);
+                    }
+                    free(nvffp->attached_gpus, M_NVIDIA);
+                    nvffp->num_attached_gpus = 0;
+                    break;
+                }
+            }
+
+            if (status != 0)
+            {
+                break;
+            }
 
             for (i = 0; i < nvffp->num_attached_gpus; i++)
             {
@@ -511,6 +551,12 @@
                         if (nvffp->attached_gpus[i] != 0)
                             nvidia_close_dev_kernel(nvffp->attached_gpus[i], sp);
                     }
+                    /* every GPU of the list was checked: give them all back */
+                    for (i = 0; i < nvffp->num_attached_gpus; i++)
+                    {
+                        if (nvffp->attached_gpus[i] != 0)
+                            nvga_client_forget(nvffp->attached_gpus[i], nvffp);
+                    }
                     free(nvffp->attached_gpus, M_NVIDIA);
                     nvffp->num_attached_gpus = 0;
 
@@ -629,7 +675,11 @@
         for (i = 0; i < nvffp->num_attached_gpus; i++)
         {
             if (nvffp->attached_gpus[i] != 0)
+            {
                 nvidia_close_dev_kernel(nvffp->attached_gpus[i], sp);
+                /* Track #2374: the client of the GPU is gone */
+                nvga_client_forget(nvffp->attached_gpus[i], nvffp);
+            }
         }
 
         free(nvffp->attached_gpus, M_NVIDIA);
@@ -869,6 +919,12 @@
             sc->nv_state = (void *)&nvidia_ctl_state;
 
+            /*
+             * Track #2374 and #2376: the lock and the rules of the access
+             * check exist before the sysctls that read them are published,
+             * and before any client can ask for a GPU.
+             */
+            nvga_init();
             nvidia_sysctl_init();
 #if defined(__aarch64__)
             /*
              * arm64: decide the BAR memory-attribute policy (ACPI MCFG +
@@ -915,6 +971,7 @@
             NV_UMA_ZONE_FREE_STACK(sp);
 
             nvidia_sysctl_exit();
+            nvga_fini();	/* Track #2374: the access state goes with the driver */
             nvidia_linux_exit();
             nv_uvm_glue_exit();
 
@@ -2469,6 +2526,31 @@
     nv_state_t *nv
 )
 {
+    /*
+     * Track #2374: the RM asks whether it may use this GPU.  The answer is
+     * the right of the calling credential to use that GPU, decided per
+     * credential and per jail (driver/core/gpu-access/nvga_glue.h).  The
+     * control device is not a GPU: it is the only state that is allowed
+     * without a unit.  Any other state that names no device, or a device
+     * with no unit, is refused: the answer fails closed.
+     */
+    const struct nvidia_softc *sc;
+    int unit, decision, has_device, is_control;
+
+    if (nv == NULL)
+        return NV_FALSE;
+
+    /* the control state is told by its address; its os_state is never read */
+    is_control = (nv == &nvidia_ctl_state);
+    sc = is_control ? NULL : nv->os_state;
+    has_device = (sc != NULL && sc->dev != NULL);
+    unit = nvga_gate_unit(is_control, has_device,
+                          has_device ? device_get_unit(sc->dev) : NVGA_UNIT_UNKNOWN);
+
+    decision = nvga_may_use_unit(unit);
+    if (decision != NVGA_ALLOW)
+        return NV_FALSE;
+
     return NV_TRUE;
 }
 
