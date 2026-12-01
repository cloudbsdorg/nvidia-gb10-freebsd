--- nvidia/nvidia_sysctl.c.orig
+++ nvidia/nvidia_sysctl.c
@@ -14,6 +14,7 @@
 #include "nv-reg.h"
 #include "nv_version_sysctl.h"
 #include "nv_arch_floor.h"
+#include "nvga_glue.h"		/* the state of the check and of the accounting (gb10) */
 
 struct sysctl_ctx_list sysctl_ctx;
 static struct nv_version_sysctl_state nv_version_sysctl_state;
@@ -51,6 +52,12 @@
             &nv_version_sysctl_state);
     nv_arch_floor_sysctl_init(&sysctl_ctx, oid_nvidia);
 
+    /*
+     * Track #2374 and #2376: the state of the GPU access check and of the
+     * wired memory accounting, under this node.
+     */
+    nvga_sysctl_init(&sysctl_ctx, oid_nvidia);
+
     oid_registry = SYSCTL_ADD_NODE(&sysctl_ctx,
             SYSCTL_CHILDREN(oid_nvidia),
             OID_AUTO,
@@ -95,6 +102,10 @@
 
 void nvidia_sysctl_exit(void)
 {
+    /*
+     * Track #2374 and #2376: the state goes with the node.
+     */
+    nvga_sysctl_exit();
     sysctl_ctx_free(&sysctl_ctx);
     if (option_string != NULL)
         free((void *)option_string, M_NVIDIA);
