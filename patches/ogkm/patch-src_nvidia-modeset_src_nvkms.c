--- src/nvidia-modeset/src/nvkms.c.orig
+++ src/nvidia-modeset/src/nvkms.c
@@ -785,6 +785,26 @@ static void AssignFullNvKmsModesetPermissions(
     for (apiHead = 0; apiHead < pDevEvo->numApiHeads; apiHead++) {
         pPermissions->head[apiHead].dpyIdList = nvAllDpyIdList();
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
@@ -812,7 +832,13 @@ static NvBool GrabModesetOwnership(struct NvKmsPerOpen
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
@@ -944,6 +970,24 @@ static void RevokePermissionsInternal(
                              sizeof(pOpenDev->modesetPermissions));
             }
         }
+    }
+}
+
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
     }
 }
 
@@ -989,17 +1033,16 @@ static NvBool ReleaseModesetOwnership(struct NvKmsPerO
         return FALSE;
     }
 
-    FreeSwapGroups(pOpenDev);
-
-    pDevEvo->modesetOwner = NULL;
-    pDevEvo->modesetOwnerOrSubOwnerChanged = TRUE;
-    pDevEvo->handleConsoleHotplugs = TRUE;
+    CbsdDropModesetOwner(pOpenDev, NULL /* pOpenDevExclude */);
 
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
 
@@ -1555,6 +1598,10 @@ static void FreeDeviceReference(struct NvKmsPerOpen *p
 static void FreeDeviceReference(struct NvKmsPerOpen *pOpen,
                                 struct NvKmsPerOpenDev *pOpenDev)
 {
+    if (pOpenDev->pDevEvo->cbsdConsoleOwner == pOpenDev) {
+        CbsdClearConsoleOwner(pOpenDev->pDevEvo);
+    }
+
     /* Disable all client-owned vblank sync objects that still exist. */
     DisableRemainingVblankSyncObjects(pOpen, pOpenDev);
 
@@ -4757,7 +4804,52 @@ static NvBool AccelVblankSemControls(
 
     return TRUE;
 }
+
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
@@ -4994,6 +5086,7 @@ NvBool nvKmsIoctl(
         ENTRY(NVKMS_IOCTL_FRAMEBUFFER_CONSOLE_DISABLED, FramebufferConsoleDisabled),
         ENTRY(NVKMS_IOCTL_REGISTER_VBLANK_INTR_CALLBACK, RegisterVblankIntrCallback),
         ENTRY(NVKMS_IOCTL_UNREGISTER_VBLANK_INTR_CALLBACK, UnregisterVblankIntrCallback),
+        ENTRY(NVKMS_IOCTL_CBSD_SET_CONSOLE_OWNER, CbsdSetConsoleOwner),
     };
 
     struct NvKmsPerOpen *pOpen = pOpenVoid;
@@ -6336,9 +6429,14 @@ static void ConsoleRestoreTimerFired(void *dataPtr, Nv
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
 
@@ -6871,7 +6969,11 @@ void nvKmsResume(NvU32 gpuId)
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
