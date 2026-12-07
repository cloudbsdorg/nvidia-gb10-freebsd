--- src/nvidia-modeset/src/nvkms.c.orig
+++ src/nvidia-modeset/src/nvkms.c
@@ -2311,6 +2311,17 @@
     struct NvKmsPerOpenDisp *pOpenDisp;
     NVDispEvoPtr pDispEvo;
 
+    /*
+     * CloudBSD (Track #2375): the cursor image is drawn on the screen, and
+     * this command takes no modeset ownership, so the core asks nothing else.
+     * Ask the OS layer first, before any lookup or hardware access: a client
+     * that holds no seat grant gets EPERM and nothing changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
+
     if (!GetPerOpenDevAndDisp(pOpen,
                               pParams->request.deviceHandle,
                               pParams->request.dispHandle,
@@ -2341,6 +2352,17 @@
     struct NvKmsMoveCursorParams *pParams = pParamsVoid;
     struct NvKmsPerOpenDisp *pOpenDisp;
     NVDispEvoPtr pDispEvo;
+
+    /*
+     * CloudBSD (Track #2375): the cursor moves on the screen, and this command
+     * takes no modeset ownership, so the core asks nothing else. Ask the OS
+     * layer first, before any lookup or hardware access: a client that holds
+     * no seat grant gets EPERM and nothing changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
 
     pOpenDisp = GetPerOpenDisp(pOpen,
                                pParams->request.deviceHandle,
@@ -3149,6 +3171,18 @@
 {
     struct NvKmsSetDpyAttributeParams *pParams = pParamsVoid;
     NVDpyEvoPtr pDpyEvo;
+
+    /*
+     * CloudBSD (Track #2375): a display attribute (power, backlight, colour)
+     * changes what the screen shows, and this command takes no modeset
+     * ownership, so the core asks nothing else. Ask the OS layer first, before
+     * any lookup or hardware access: a client that holds no seat grant gets
+     * EPERM and nothing changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
 
     pDpyEvo = GetPerOpenDpy(pOpen,
                             pParams->request.deviceHandle,
@@ -3441,6 +3475,17 @@
     struct NvKmsSetLayerPositionParams *pParams = pParamsVoid;
     struct NvKmsPerOpenDev *pOpenDev;
 
+    /*
+     * CloudBSD (Track #2375): a layer moves on the screen, and this command
+     * takes no modeset ownership, so the core asks nothing else. Ask the OS
+     * layer first, before any lookup or hardware access: a client that holds
+     * no seat grant gets EPERM and nothing changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
+
     pOpenDev = GetPerOpenDev(pOpen, pParams->request.deviceHandle);
 
     if (pOpenDev == NULL) {
@@ -4525,6 +4570,18 @@
     NVVblankSyncObjectRec *vblankSyncObjects = NULL;
     NVDispEvoPtr pDispEvo = NULL;
     NVEvoUpdateState updateState = { };
+
+    /*
+     * CloudBSD (Track #2375): a vblank sync object is programmed into the head
+     * and a hardware update is kicked, and this command takes no modeset
+     * ownership, so the core asks nothing else. Ask the OS layer first, before
+     * any lookup or hardware access: a client that holds no seat grant gets
+     * EPERM and nothing changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
 
     /* Obtain the Head State. */
     pOpenDisp = GetPerOpenDisp(pOpen, pParams->request.deviceHandle,
@@ -5037,6 +5094,18 @@
 
     const struct NvKmsVrrSignalSemaphoreParams *pParams = pParamsVoid;
     NvS32 vrrSemaphoreIndex = pParams->request.vrrSemaphoreIndex;
+
+    /*
+     * CloudBSD (Track #2375): the VRR semaphore releases a wait of the display
+     * owner, and this command takes no modeset ownership, so the core asks
+     * nothing else. Ask the OS layer first, before any lookup or hardware
+     * access: a client that holds no seat grant gets EPERM and nothing
+     * changes.
+     */
+    if (!nvkms_cbsd_display_write_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
 
     pOpenDev = GetPerOpenDev(pOpen, pParams->request.deviceHandle);
     if (pOpenDev == NULL) {
