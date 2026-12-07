--- nvidia-modeset/nvidia-modeset-freebsd.c.orig
+++ nvidia-modeset/nvidia-modeset-freebsd.c
@@ -27,4 +27,6 @@
 #include <sys/file.h>
 #include <sys/proc.h>
+#include <sys/jail.h>
+#include <sys/ucred.h>
 #include <sys/stack.h>
 #include <sys/sysproto.h>
@@ -37,4 +39,6 @@
 #include "nv-modeset-interface.h"
 #include "nv-kthread-q.h"
+#include "nv_seat_glue.h"
+#include "nv_version_sysctl.h"
 
 #include "nv-retpoline.h"
@@ -55,4 +59,11 @@
     #include "machine/../linux32/linux.h"
     #include "machine/../linux32/linux32_proto.h"
+  #elif defined(NVCPU_AARCH64)
+    /*
+     * arm64 has a native (64-bit) Linuxulator and no linux32: the Linux
+     * types and struct linux_ioctl_args come from arm64/linux.
+     */
+    #include <arm64/linux/linux.h>
+    #include <arm64/linux/linux_proto.h>
   #endif
   #include <compat/linux/linux_ioctl.h>
@@ -1083,4 +1094,10 @@
     nvkms_close_common(popen);
 }
+
+/*
+ * CloudBSD (Track #2375): who is told when the seat grant is revoked; the
+ * seat ioctl below tells them.
+ */
+#include "nv_seat_watch.h"
 
 static int nvkms_ioctl(
@@ -1104,5 +1121,39 @@
     size = IOCPARM_LEN(cmd);
     nr = cmd & 0xFF;
+
+    /*
+     * CloudBSD (Track #2375): the seat control ioctl.  It says who may
+     * take the display, so it is the seat daemon's alone; the seat glue
+     * refuses it for anybody else.
+     */
+    if (nr == NVKMS_IOCTL_CBSD_SEAT_CMD) {
+        if (size != sizeof(struct NvKmsCbsdSeatParams)) {
+            return EINVAL;
+        }
+
+        if (curthread->td_ucred == NULL) {
+            return EPERM;
+        }
 
+        /*
+         * A root inside a jail is not the seat daemon: a jailed
+         * credential is passed as no user at all.
+         */
+        status = nv_seat_ioctl((struct NvKmsCbsdSeatParams *)data,
+                              jailed(curthread->td_ucred) ? NV_SEAT_UID_NONE :
+                              (unsigned int)curthread->td_ucred->cr_uid);
+
+        /*
+         * A revoke is told to the modules that hold the display for the
+         * session (the native DRM module), after the grant is gone: they
+         * release the display at once.
+         */
+        if (status == 0 &&
+            ((struct NvKmsCbsdSeatParams *)data)->op == NVKMS_CBSD_SEAT_REVOKE) {
+            nv_seat_watch_notify_revoked(nv_seat_epoch_get());
+        }
+        return status;
+    }
+
     /* The only supported ioctl is NVKMS_IOCTL_CMD. */
 
@@ -1118,6 +1169,164 @@
 
     return status;
+}
+
+/*
+ * CloudBSD (Track #2375): the seat checks of the display.
+ *
+ * Two hooks answer for the core: may this client take modeset ownership,
+ * and may it change what the screen shows without taking it.  Both read the
+ * credential of the caller, not the one of the file: the seat daemon hands
+ * its file to the session, and the session may hand it on.  A file that
+ * reaches somebody else must not give them the display.
+ *
+ * A kernel-space client (the console owner of Track #2448 and the native
+ * DRM module) asks from a kernel thread now and then, and has no
+ * credential of its own; it is always allowed.
+ */
+/* A refusal is logged at most this many times a second, for each operation. */
+#define NV_SEAT_REFUSAL_LOGS_PER_SECOND 1
+
+static struct timeval nv_seat_log_last[NV_SEAT_OP_COUNT];
+static int nv_seat_log_pps[NV_SEAT_OP_COUNT];
+
+/*
+ * What the log says an operation was: "display <word> refused for uid N".
+ * One entry per operation of enum NvKmsCbsdSeatOp, each bound to its value
+ * by a designated initializer; an operation added without a word logs "?".
+ */
+static const char *const nv_seat_op_word[NV_SEAT_OP_COUNT] = {
+    [NV_SEAT_OP_GRAB] = "grab",
+    [NV_SEAT_OP_DISPLAY_WRITE] = "write",
+    [NV_SEAT_OP_DRM_MASTER] = "grab",
+    [NV_SEAT_OP_DRM_DISPLAY_WRITE] = "write",
+    [NV_SEAT_OP_DRM_DELEGATE] = "delegation",
+    [NV_SEAT_OP_DRM_SCANOUT_READ] = "scanout read",
+};
+
+/*
+ * The credential to hand to the seat policy.  False when a user-space
+ * client has no credential at all.
+ */
+static NvBool
+nv_seat_caller(NvBool isKernelClient, unsigned int *uid, unsigned int *gid)
+{
+    struct ucred *cred = curthread->td_ucred;
+
+    *uid = 0;
+    *gid = 0;
+
+    if (!isKernelClient) {
+        if (cred == NULL) {
+            return NV_FALSE;
+        }
+
+        /* A root inside a jail is no better than a stranger. */
+        *uid = jailed(cred) ? NV_SEAT_UID_NONE : (unsigned int)cred->cr_uid;
+        *gid = (unsigned int)cred->cr_gid;
+    }
+    return NV_TRUE;
+}
+
+/*
+ * The one decision: may this caller do this operation?  The rule is the
+ * seat grant for every operation, the policy knows no other.  A refusal
+ * says why, at most once a second for each operation (a client may send
+ * display writes at every frame, and a refused grab looks like "somebody
+ * already owns the display" to the client).  The caller must pass an
+ * operation below NV_SEAT_OP_COUNT.
+ */
+static NvBool
+nv_seat_decide(enum NvKmsCbsdSeatOp op, NvBool isKernelClient)
+{
+    unsigned int uid, gid;
+
+    if (!nv_seat_caller(isKernelClient, &uid, &gid)) {
+        return NV_FALSE;
+    }
+
+    if (nv_seat_grab_allowed(isKernelClient ? 1 : 0, uid, gid)) {
+        return NV_TRUE;
+    }
+
+    if (ppsratecheck(&nv_seat_log_last[op], &nv_seat_log_pps[op],
+                     NV_SEAT_REFUSAL_LOGS_PER_SECOND)) {
+        printf("nvidia-modeset: display %s refused for uid %u%s: the seat "
+               "daemon has not granted it the display "
+               "(see hw.nvidiamodeset.seat_granted)\n",
+               nv_seat_op_word[op] != NULL ? nv_seat_op_word[op] : "?", uid,
+               op >= NV_SEAT_OP_FIRST_DRM ? " through DRM" : "");
+    }
+    return NV_FALSE;
+}
+
+/* CloudBSD (Track #2375): may this client take modeset ownership? */
+NvBool
+nvkms_cbsd_modeset_grab_allowed(NvBool isKernelClient)
+{
+    return nv_seat_decide(NV_SEAT_OP_GRAB, isKernelClient);
+}
+
+/*
+ * CloudBSD (Track #2375): may this client change what the screen shows?
+ *
+ * The six commands of the core that write the display without taking
+ * ownership ask here before anything else (cursor image and position,
+ * dpy attributes, layer position, vblank sync object, VRR semaphore).
+ */
+NvBool
+nvkms_cbsd_display_write_allowed(NvBool isKernelClient)
+{
+    return nv_seat_decide(NV_SEAT_OP_DISPLAY_WRITE, isKernelClient);
+}
+
+/*
+ * CloudBSD (Track #2375): may the user-space caller behind the native DRM
+ * module do this?  The module is a kernel client of the core, so it asks
+ * here, through the KAPI, for the caller of its ioctl: the credential is
+ * the thread's, never a kernel client's.  An unknown operation is refused.
+ */
+NvBool
+nvkms_cbsd_seat_allowed(NvU32 op)
+{
+    if (op >= NV_SEAT_OP_COUNT) {
+        return NV_FALSE;
+    }
+    return nv_seat_decide((enum NvKmsCbsdSeatOp)op, NV_FALSE);
+}
+
+/*
+ * CloudBSD (Track #2375): the native DRM module registers, or removes, the
+ * callback that tells it the seat grant is revoked.
+ * A notice that arrives after the next session was granted releases that
+ * session's display too; the session's next permitted write takes it again
+ * (a black frame, no lost state).
+ */
+NvBool
+nvkms_cbsd_seat_watch(void (*revoked)(void *data, NvU32 epoch), void *data)
+{
+    int error = nv_seat_watch_set(revoked, data);
+
+    if (error == 0) {
+        return NV_TRUE;
+    }
+
+    /* Removing what was never registered is a module that did not load. */
+    if (revoked != NULL) {
+        printf("nvidia-modeset: seat watch registration refused (error %d): "
+               "%s; the module cannot be told when the seat grant is "
+               "revoked\n", error,
+               error == EEXIST ? "an entry exists for this device" :
+               "all entries are taken");
+    }
+    return NV_FALSE;
 }
 
+/* CloudBSD (Track #2375): the epoch of the seat grant, for the DRM module. */
+NvU32
+nvkms_cbsd_seat_epoch(void)
+{
+    return (NvU32)nv_seat_epoch_get();
+}
+
 static int nvkms_open(
     struct cdev *dev,
@@ -1324,4 +1533,17 @@
         mtx_init(&nvkms_timers.lock, "nvidia-modeset timer lock", NULL, MTX_SPIN);
 
+        /* CloudBSD (Track #2375): the seat watch registry, before the node. */
+        nv_seat_watch_init();
+
+        /*
+         * CloudBSD (Track #2375): the node is 0660 root:video (the group
+         * policy patch sets that, after this one).  The seat daemon keeps
+         * its file open and stays the owner of the display; a user of the
+         * video group may open the node, but the grab path refuses anybody
+         * the seat daemon has not granted the display to.
+         * The seat lock and policy exist before the node can be opened.
+         */
+        nv_seat_init();
+
         nvkms_dev = make_dev(&nvkms_cdevsw,
                              NVKMS_CDEV_MINOR,
@@ -1333,4 +1555,6 @@
             sx_destroy(&nvkms_module.lock);
             mtx_destroy(&nvkms_timers.lock);
+            nv_seat_watch_exit();
+            nv_seat_exit();
             sx_destroy(&nvkms_lock);
 
@@ -1354,4 +1578,6 @@
         nvkms_linux_compat_load();
 
+        nv_version_sysctl_modeset_init(NV_VERSION_STRING);
+        nv_seat_sysctl_init();
         return 0;
 
@@ -1437,4 +1663,7 @@
 
         nvkms_free_rm();
+        nv_seat_watch_exit();
+        nv_seat_exit();
+        nv_version_sysctl_modeset_exit();
         return 0;
 
@@ -1457,5 +1686,7 @@
                SI_ORDER_ANY);               /* initialization order */
 
-MODULE_VERSION(nvidia_modeset, 1);
+/* 2: getSystemMemoryHandleFromPageArray; 3: setConsoleOwner; 4: cbsdSeatAllowed;
+ * 5: cbsdSeatWatch; 6: cbsdSeatEpoch */
+MODULE_VERSION(nvidia_modeset, 6);
 
 MODULE_DEPEND(nvidia_modeset,               /* module name */
@@ -1464,8 +1695,15 @@
 
 #if defined(NVKMS_SUPPORT_LINUX_COMPAT)
+#if defined(NVCPU_AARCH64)
 MODULE_DEPEND(nvidia_modeset,               /* module name */
+              linux64elf,                   /* arm64's 64-bit Linuxulator */
+              1, 1, 1);                     /* vmin, vpref, vmax */
+#else
+MODULE_DEPEND(nvidia_modeset,               /* module name */
               linux,                        /* prerequisite module */
               1, 1, 1);                     /* vmin, vpref, vmax */
-#if defined(NVCPU_X86_64)
+#endif
+/* the kernel linker resolves only from a module's own dependencies */
+#if defined(NVCPU_X86_64) || defined(NVCPU_AARCH64)
 MODULE_DEPEND(nvidia_modeset,               /* module name */
               linux_common,                 /* prerequisite module */
