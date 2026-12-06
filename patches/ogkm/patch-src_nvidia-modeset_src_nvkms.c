--- src/nvidia-modeset/src/nvkms.c.orig
+++ src/nvidia-modeset/src/nvkms.c
@@ -935,6 +935,26 @@
                 nvAllDpyIdList();
         }
     }
+}
+
+static void RevokePermissionsInternal(
+    const NvU32 typeBitmask,
+    NVDevEvoRec *pDevEvo,
+    const struct NvKmsPerOpenDev *pOpenDevExclude);
+
+static void
+CbsdDropModesetOwner(struct NvKmsPerOpenDev *pOpenDev,
+                     struct NvKmsPerOpenDev *pOpenDevExclude)
+{
+    NVDevEvoPtr pDevEvo = pOpenDev->pDevEvo;
+
+    FreeSwapGroups(pOpenDev);
+    pDevEvo->modesetOwner = NULL;
+    pDevEvo->modesetOwnerOrSubOwnerChanged = TRUE;
+    RevokePermissionsInternal(NVBIT(NV_KMS_PERMISSIONS_TYPE_FLIPPING) |
+                              NVBIT(NV_KMS_PERMISSIONS_TYPE_MODESET) |
+                              NVBIT(NV_KMS_PERMISSIONS_TYPE_SUB_OWNER),
+                              pDevEvo, pOpenDevExclude);
 }
 
 static void AssignFullNvKmsPermissions(
@@ -950,19 +970,40 @@
 /*!
  * Set the modeset owner to pOpenDev
  *
+ * \param   pOpen       The per-open structure of the client that asks.
  * \param   pOpenDev    The per-open device structure for the new modeset owner.
  * \return  FALSE if there was already a modeset owner. TRUE otherwise.
  */
-static NvBool GrabModesetOwnership(struct NvKmsPerOpenDev *pOpenDev)
+static NvBool GrabModesetOwnership(struct NvKmsPerOpen *pOpen,
+                                   struct NvKmsPerOpenDev *pOpenDev)
 {
     NVDevEvoPtr pDevEvo = pOpenDev->pDevEvo;
 
+    /*
+     * CloudBSD (Track #2375): the display belongs to the seat.  The seat
+     * daemon (root) owns it, and a user-space client may take it only
+     * while the seat daemon has granted it to that credential.  The OS
+     * layer owns the policy; ask it before anything changes, so a client
+     * that may not have the display cannot make the console owner give it
+     * up either.
+     */
+    if (!nvkms_cbsd_modeset_grab_allowed(
+            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {
+        return FALSE;
+    }
+
     if (pDevEvo->modesetOwner == pOpenDev) {
         return TRUE;
     }
 
     if (pDevEvo->modesetOwner != NULL) {
-        return FALSE;
+        if ((pDevEvo->modesetOwner == pDevEvo->cbsdConsoleOwner) &&
+            (pOpenDev != pDevEvo->cbsdConsoleOwner)) {
+            pDevEvo->cbsdConsoleYield(pDevEvo->cbsdConsoleArg);
+            CbsdDropModesetOwner(pDevEvo->cbsdConsoleOwner, pOpenDev);
+        } else {
+            return FALSE;
+        }
     }
 
     /*
@@ -1104,6 +1145,24 @@
     }
 }
 
+static void RestoreConsole(NVDevEvoPtr pDevEvo);
+
+static void
+CbsdClearConsoleOwner(NVDevEvoPtr pDevEvo)
+{
+    pDevEvo->cbsdConsoleOwner = NULL;
+    pDevEvo->cbsdConsoleYield = NULL;
+    pDevEvo->cbsdConsoleReclaim = NULL;
+    pDevEvo->cbsdConsoleArg = NULL;
+
+    if (pDevEvo->modesetOwner == NULL) {
+        pDevEvo->handleConsoleHotplugs = TRUE;
+        RestoreConsole(pDevEvo);
+    } else {
+        pDevEvo->handleConsoleHotplugs = FALSE;
+    }
+}
+
 static void RestoreConsole(NVDevEvoPtr pDevEvo)
 {
     // Try to issue a modeset and flip to the framebuffer console surface.
@@ -1146,17 +1205,16 @@
         return FALSE;
     }
 
-    FreeSwapGroups(pOpenDev);
+    CbsdDropModesetOwner(pOpenDev, NULL /* pOpenDevExclude */);
 
-    pDevEvo->modesetOwner = NULL;
-    pDevEvo->modesetOwnerOrSubOwnerChanged = TRUE;
-    pDevEvo->handleConsoleHotplugs = TRUE;
-
-    RestoreConsole(pDevEvo);
-    RevokePermissionsInternal(NVBIT(NV_KMS_PERMISSIONS_TYPE_FLIPPING) |
-                              NVBIT(NV_KMS_PERMISSIONS_TYPE_MODESET) |
-                              NVBIT(NV_KMS_PERMISSIONS_TYPE_SUB_OWNER),
-                              pDevEvo, NULL /* pOpenDevExclude */);
+    if (pOpenDev == pDevEvo->cbsdConsoleOwner) {
+        CbsdClearConsoleOwner(pDevEvo);
+    } else if (pDevEvo->cbsdConsoleOwner != NULL) {
+        pDevEvo->cbsdConsoleReclaim(pDevEvo->cbsdConsoleArg);
+    } else {
+        pDevEvo->handleConsoleHotplugs = TRUE;
+        RestoreConsole(pDevEvo);
+    }
     return TRUE;
 }
 
@@ -1618,6 +1676,10 @@
 static void FreeDeviceReference(struct NvKmsPerOpen *pOpen,
                                 struct NvKmsPerOpenDev *pOpenDev)
 {
+    if (pOpenDev->pDevEvo->cbsdConsoleOwner == pOpenDev) {
+        CbsdClearConsoleOwner(pOpenDev->pDevEvo);
+    }
+
     /* Disable all client-owned vblank sync objects that still exist. */
     DisableRemainingVblankSyncObjects(pOpen, pOpenDev);
 
@@ -3402,7 +3464,7 @@
     }
 
     // The only kind of ownership right now is modeset ownership.
-    return GrabModesetOwnership(pOpenDev);
+    return GrabModesetOwnership(pOpen, pOpenDev);
 }
 
 static NvBool ReleaseOwnership(struct NvKmsPerOpen *pOpen, void *pParamsVoid)
@@ -4985,6 +5047,51 @@
     return TRUE;
 }
 
+static NvBool CbsdSetConsoleOwner(
+    struct NvKmsPerOpen *pOpen,
+    void *pParamsVoid)
+{
+    const struct NvKmsCbsdSetConsoleOwnerParams *pParams = pParamsVoid;
+    struct NvKmsPerOpenDev *pOpenDev =
+        GetPerOpenDev(pOpen, pParams->request.deviceHandle);
+    NVDevEvoPtr pDevEvo;
+
+    if (pOpenDev == NULL) {
+        return FALSE;
+    }
+
+    if (pOpen->clientType != NVKMS_CLIENT_KERNEL_SPACE) {
+        return FALSE;
+    }
+
+    if ((pParams->request.yield == NULL) !=
+        (pParams->request.reclaim == NULL)) {
+        return FALSE;
+    }
+
+    pDevEvo = pOpenDev->pDevEvo;
+
+    if (pParams->request.yield != NULL) {
+        if (pDevEvo->modesetOwner != pOpenDev) {
+            return FALSE;
+        }
+
+        pDevEvo->cbsdConsoleOwner = pOpenDev;
+        pDevEvo->cbsdConsoleYield = pParams->request.yield;
+        pDevEvo->cbsdConsoleReclaim = pParams->request.reclaim;
+        pDevEvo->cbsdConsoleArg = pParams->request.arg;
+        pDevEvo->handleConsoleHotplugs = FALSE;
+    } else {
+        if (pDevEvo->cbsdConsoleOwner != pOpenDev) {
+            return FALSE;
+        }
+
+        CbsdClearConsoleOwner(pDevEvo);
+    }
+
+    return TRUE;
+}
+
 static NvBool FramebufferConsoleDisabled(
     struct NvKmsPerOpen *pOpen,
     void *pParamsVoid)
@@ -5137,6 +5244,7 @@
         ENTRY(NVKMS_IOCTL_ACCEL_VBLANK_SEM_CONTROLS, AccelVblankSemControls),
         ENTRY(NVKMS_IOCTL_VRR_SIGNAL_SEMAPHORE, VrrSignalSemaphore),
         ENTRY(NVKMS_IOCTL_FRAMEBUFFER_CONSOLE_DISABLED, FramebufferConsoleDisabled),
+        ENTRY(NVKMS_IOCTL_CBSD_SET_CONSOLE_OWNER, CbsdSetConsoleOwner),
     };
 
     struct NvKmsPerOpen *pOpen = pOpenVoid;
@@ -6396,9 +6504,14 @@
 {
     NVDevEvoPtr pDevEvo = dataPtr;
 
-    if (pDevEvo->modesetOwner == NULL && pDevEvo->handleConsoleHotplugs) {
+    if (pDevEvo->modesetOwner == NULL &&
+        (pDevEvo->handleConsoleHotplugs || pDevEvo->cbsdConsoleOwner != NULL)) {
         pDevEvo->skipConsoleRestore = FALSE;
-        nvEvoRestoreConsole(pDevEvo, TRUE /* allowMST */);
+        if (pDevEvo->cbsdConsoleOwner != NULL) {
+            pDevEvo->cbsdConsoleReclaim(pDevEvo->cbsdConsoleArg);
+        } else {
+            nvEvoRestoreConsole(pDevEvo, TRUE /* allowMST */);
+        }
     }
 }
 
@@ -6882,7 +6995,11 @@
                     // Hardware state was lost, so we need to force a console
                     // restore.
                     pDevEvo->skipConsoleRestore = FALSE;
-                    RestoreConsole(pDevEvo);
+                    if (pDevEvo->cbsdConsoleOwner != NULL) {
+                        pDevEvo->cbsdConsoleReclaim(pDevEvo->cbsdConsoleArg);
+                    } else {
+                        RestoreConsole(pDevEvo);
+                    }
                 }
             }
         }
