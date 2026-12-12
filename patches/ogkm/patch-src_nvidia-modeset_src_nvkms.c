--- src/nvidia-modeset/src/nvkms.c.orig
+++ src/nvidia-modeset/src/nvkms.c
@@ -920,6 +920,26 @@ static void AssignFullNvKmsModesetPermissions(
     }
 }
 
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
+}
+
 static void AssignFullNvKmsPermissions(
     struct NvKmsPerOpenDev *pOpenDev
 )
@@ -945,7 +965,13 @@ static NvBool GrabModesetOwnership(struct NvKmsPerOpenDev *pOpenDev)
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
@@ -1080,6 +1106,24 @@ static void RevokePermissionsInternal(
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
@@ -1122,17 +1166,16 @@ static NvBool ReleaseModesetOwnership(struct NvKmsPerOpenDev *pOpenDev)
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
 
@@ -1588,6 +1631,10 @@ static void DisableRemainingVblankSemControls(
 static void FreeDeviceReference(struct NvKmsPerOpen *pOpen,
                                 struct NvKmsPerOpenDev *pOpenDev)
 {
+    if (pOpenDev->pDevEvo->cbsdConsoleOwner == pOpenDev) {
+        CbsdClearConsoleOwner(pOpenDev->pDevEvo);
+    }
+
     /* Disable all client-owned vblank sync objects that still exist. */
     DisableRemainingVblankSyncObjects(pOpen, pOpenDev);
 
@@ -4906,6 +4953,51 @@ static NvBool AccelVblankSemControls(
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
@@ -5056,6 +5148,7 @@ NvBool nvKmsIoctl(
         ENTRY(NVKMS_IOCTL_DISABLE_VBLANK_SEM_CONTROL, DisableVblankSemControl),
         ENTRY(NVKMS_IOCTL_ACCEL_VBLANK_SEM_CONTROLS, AccelVblankSemControls),
         ENTRY(NVKMS_IOCTL_FRAMEBUFFER_CONSOLE_DISABLED, FramebufferConsoleDisabled),
+        ENTRY(NVKMS_IOCTL_CBSD_SET_CONSOLE_OWNER, CbsdSetConsoleOwner),
     };
 
     struct NvKmsPerOpen *pOpen = pOpenVoid;
@@ -6336,9 +6429,14 @@ static void ConsoleRestoreTimerFired(void *dataPtr, NvU32 dataU32)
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
 
@@ -6821,7 +6919,11 @@ void nvKmsResume(NvU32 gpuId)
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
