--- src/nvidia-modeset/kapi/interface/nvkms-kapi.h.orig
+++ src/nvidia-modeset/kapi/interface/nvkms-kapi.h
/* CPD-OFF -- this patch and its twin edit two copies of the KAPI table header that must stay byte-identical (tests/kapi_table_test.sh); the duplication is the point */
@@ -619,7 +619,36 @@
     void (*remove)(NvU32 gpuId);
     void (*probe)(const struct NvKmsKapiGpuInfo *gpu_info);
 };
+
+/*
+ * CloudBSD (Track #2228): the layout of struct NvKmsKapiFunctionsTable.
+ * nvidia-drm.ko and nvidia-modeset.ko keep a copy of the table; the driver's
+ * own version check (NV_VERSION_STRING) does not notice a member appended to
+ * it, and a newer nvidia-modeset.ko would write one pointer past an older
+ * nvidia-drm.ko's table.  Both modules append this tag to the version string
+ * they compare, and nvidia-modeset.ko compares before it writes any member.
+ * Bump the number whenever a member is added or the table changes.  (The
+ * nvidia_modeset kld version and the matching MODULE_DEPEND in nvidia-drm
+ * make kldload refuse a mix before any code runs.)
+ * 3 adds setConsoleOwner.  4 adds cbsdSeatAllowed.  5 adds cbsdSeatWatch.  6 adds cbsdSeatEpoch and
+ * the epoch argument of the revoke callback.
+ */
+#define NVKMS_KAPI_CBSD_LAYOUT "+cbsd-kapi.6"
 
+/*
+ * CloudBSD (Track #2375): what cbsdSeatAllowed() is asked.  The native DRM
+ * module asks the seat about the user-space caller of its ioctl; each
+ * value is one kind of request (the OS layer maps it to its own operation
+ * and logs one word for it).  The order is part of the table's layout.
+ */
+enum NvKmsKapiCbsdSeatOp {
+    NVKMS_KAPI_CBSD_SEAT_OP_MASTER,        /* take DRM master and the display */
+    NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE, /* change what the screen shows */
+    NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE,      /* hand the display to another fd */
+    NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ,  /* read back the scanned-out buffer */
+    NVKMS_KAPI_CBSD_SEAT_OP_COUNT
+};
+
 struct NvKmsKapiFunctionsTable {
 
     /*!
@@ -1605,7 +1634,110 @@
     (*framebufferConsoleDisabled)
     (
         struct NvKmsKapiDevice *device
+    );
+
+    /*
+     * CloudBSD (Track #2228): import an array of wired pages as a memory
+     * handle.  nvidia-drm.ko and nvidia-modeset.ko each keep a copy of this
+     * table and are built from this header together.
+     *
+     * \param [in]  device  A device allocated using allocateDevice().
+     *
+     * \param [in]  pages   Array of vm_page pointers, one per page, each
+     *                      wired once, allocated by the OS layer
+     *                      (nv_import_pages()).
+     *
+     * \param [in]  limit   Size, in bytes, of the memory, minus one.
+     *
+     * \param [out] pPagesTaken
+     *                      NV_TRUE when the RM owns the array now (on
+     *                      success, and on a failure after it took it):
+     *                      the caller must not touch it again.  NV_FALSE
+     *                      when the caller still owns it and must give it
+     *                      back (nv_unimport_pages()).
+     *
+     * The memory is requested write-back; the page-array path refuses
+     * anything else.
+     *
+     * \return A valid memory handle on success, NULL on failure.
+     */
+    struct NvKmsKapiMemory*
+    (*getSystemMemoryHandleFromPageArray)
+    (
+        struct NvKmsKapiDevice *device,
+        NvP64 pages,
+        NvU32 limit,
+        NvBool *pPagesTaken
     );
+
+    /*
+     * CloudBSD (Track #2448): make this device the console owner.  The device
+     * must hold modeset ownership.  When another client grabs ownership,
+     * NVKMS calls yield(arg) and hands ownership over.  When that client
+     * releases it, NVKMS calls reclaim(arg) instead of restoring the firmware
+     * console.  NULL for both callbacks clears the console owner.
+     *
+     * Both callbacks run with the NVKMS lock held; they must not call into
+     * the KAPI table or take a lock that a KAPI caller holds.  NVKMS timers on
+     * FreeBSD run under the same lock, so there is no lock-free context to
+     * defer to.  reclaim may be called more than once for one release
+     * (release, the console restore timer, resume), so it must be idempotent.
+     * yield is called once per grab.
+     */
+    NvBool (*setConsoleOwner)(struct NvKmsKapiDevice *device,
+                              void (*yield)(void *arg),
+                              void (*reclaim)(void *arg),
+                              void *arg);
+
+    /*
+     * CloudBSD (Track #2375): may the user-space caller of the current
+     * ioctl do this?  nvidia-drm.ko is a kernel client of NVKMS, so the
+     * core cannot see who is behind it; the module asks here, from the
+     * thread of the caller, before it acts for it.  The answer is the seat
+     * grant (nvidia-modeset's OS layer judges the credential of the calling
+     * thread; root and the granted session pass, a jailed caller never).
+     * An operation outside the enum is refused.
+     *
+     * \return NV_TRUE when the caller may, NV_FALSE (refused) otherwise.
+     */
+    NvBool (*cbsdSeatAllowed)(enum NvKmsKapiCbsdSeatOp op);
+
+    /*
+     * CloudBSD (Track #2375): be told when the seat grant is revoked.  The
+     * display belongs to the granted session; when the seat daemon takes
+     * the grant back, the module that holds modeset ownership for that
+     * session must give it up at once, so the console or the next session
+     * can take the display.  The OS layer calls revoked(data) from the
+     * thread that revoked, with the seat-watch lock held shared and no other
+     * lock of this module: it may sleep and may call back into this table,
+     * but it must not call cbsdSeatWatch() (it would wait for the lock it
+     * runs under).  Call cbsdSeatWatch() with no NVKMS lock held: the order
+     * is the seat-watch lock, then the NVKMS locks.  A module registers once, when
+     * its device is created, and removes the entry when the device goes: a
+     * revoke is then told whether or not the module holds the display yet.
+     * The release must not depend on the seat question: the grant is gone
+     * when the callback runs.
+     *
+     * revoked non-NULL: register the pair (revoked, data); NV_FALSE when the
+     * registry is full or an entry with this data exists.
+     * revoked NULL: remove the entry registered with data (NV_FALSE if none); once this
+     * returns no callback of that entry is running or will run.
+     *
+     * \return NV_TRUE when the registry changed, NV_FALSE otherwise.
+     */
+    NvBool (*cbsdSeatWatch)(
+        void (*revoked)(void *data, NvU32 epoch),
+        void *data);
+
+    /*
+     * CloudBSD (Track #2375): the epoch of the seat grant.  It moves on every
+     * grant and every revoke.  A revoke notice carries the epoch of the
+     * revoke; a module that took the display records the epoch it read right
+     * after the grab and releases only for a notice with a greater epoch, so a
+     * notice that arrives late can never release the display of a session
+     * that was granted after the revoke it announces.
+     */
+    NvU32 (*cbsdSeatEpoch)(void);
 };
 
 /** @} */
/* CPD-ON */
