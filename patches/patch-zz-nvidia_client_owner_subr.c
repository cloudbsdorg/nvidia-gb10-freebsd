--- nvidia/nvidia_subr.c.orig
+++ nvidia/nvidia_subr.c
@@ -370,6 +370,9 @@ int nvidia_get_card_info(void *args, int size)
     return 0;
 }
 
+/* Track #2373: which nvidiactl file owns each RM client (table, hold/release, ioctl hook, close) */
+#include "nvco_glue.h"
+
 int nvidia_handle_ioctl(
     nv_state_t *nv,
     nv_freebsd_file_private_t *nvffp,
@@ -426,6 +429,19 @@ int nvidia_handle_ioctl(
         nr = xfer->cmd;
     }
 
+    /*
+     * Track #2373: a client free waits for its holds here, before fops_sx
+     * and every RM lock (see nvco_glue.h); the ioctl proper follows.
+     */
+    struct nvco_ioctl_ctx nvco_ctx;
+    const void *nvco_who = (nv->flags & NV_FLAG_CONTROL) != 0 ? nvffp : NULL;
+    int nvco_error = nvco_ioctl_begin(&nvco_ctx, nvco_who, nr, size, args);
+
+    if (nvco_error != 0) {
+        status = nvco_error;    /* EPERM (not the owner), EINTR or ERESTART: nothing was freed */
+        goto nvco_out;
+    }
+
     sx_xlock(&nvffp->fops_sx);
     sp = nvffp->fops_sp;
 
@@ -562,8 +578,11 @@ int nvidia_handle_ioctl(
             break;
     }
 
+    nvco_ioctl_end(&nvco_ctx, nvco_who, status, nr, size, args);    /* Track #2373: under fops_sx, so one file's records follow its RM order */
+
     sx_xunlock(&nvffp->fops_sx);
 
+nvco_out:
     if (args != (void *)data) {
         if (copyout(args, NvP64_VALUE(xfer->ptr), size) != 0)
             status = EFAULT;
@@ -607,6 +626,9 @@ void nvidia_close_ctl(
     struct nvidia_softc *sc = nv->os_state;
     nvidia_stack_t *sp = nvffp->fops_sp;
 
+    /* Track #2373: the file's clients stop being its own before RM frees them */
+    nvco_forget_owner(nvffp);
+
     rm_cleanup_file_private(sp, nv, &nvffp->nvfp);
 
     if (nvffp->num_attached_gpus != 0)
