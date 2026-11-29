--- nvidia/nvidia_os.c.orig	2026-11-25 10:18:51.397216000 +0000
+++ nvidia/nvidia_os.c	2026-11-25 10:18:58.493297000 +0000
@@ -173,6 +173,78 @@
-NvU64 os_max_page_size = PAGE_SIZE;
+#if defined(__aarch64__)
+/*
+ * GB10: the RM gives a client's system memory allocation the GPU's big
+ * page size (64 KiB) only when osGetSupportedSysmemPageSizeMask(), built
+ * from os_page_size..os_max_page_size, contains it; otherwise every CUDA
+ * buffer is described and mapped on the GPU in 4 KiB pages.  Linux sets
+ * os_max_page_size to PAGE_SIZE << MAX_PAGE_ORDER (4 MiB with 4 KiB
+ * pages), and nv_alloc_pages() honours the page size it is passed.
+ *
+ * The default is NVIDIA's own (PAGE_SIZE) on every card: the 4 MiB offer
+ * is for the GB10, and this driver is installed on every arm64 host,
+ * whatever card is in it.  A GB10 asks for the 4 MiB pages with the
+ * loader tunable or the sysctl below:
+ *   hw.nvidia_gb10_max_page_size=4194304
+ */
+NvU64 os_max_page_size = PAGE_SIZE;
+
+/*
+ * The value has to be a page size the RM can use: a power of two from
+ * PAGE_SIZE up to 4 MiB.  Anything else would make the RM build a mask
+ * of page sizes that nv_alloc_pages() cannot honour, so the sysctl and
+ * the loader tunable refuse it and keep the value they had.
+ */
+#define NV_GB10_MAX_PAGE_SIZE_LIMIT (4UL << 20)
+
+static int
+nv_gb10_max_page_size_ok(uint64_t v)
+{
+    return (v >= PAGE_SIZE && v <= NV_GB10_MAX_PAGE_SIZE_LIMIT &&
+        (v & (v - 1)) == 0);
+}
+
+static int
+nv_gb10_max_page_size_sysctl(SYSCTL_HANDLER_ARGS)
+{
+    uint64_t v = os_max_page_size;
+    int error;
+
+    error = sysctl_handle_64(oidp, &v, 0, req);
+    if (error != 0 || req->newptr == NULL)
+        return (error);
+    if (!nv_gb10_max_page_size_ok(v))
+        return (EINVAL);
+    os_max_page_size = v;
+    return (0);
+}
+SYSCTL_PROC(_hw, OID_AUTO, nvidia_gb10_max_page_size,
+    CTLTYPE_U64 | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, 0,
+    nv_gb10_max_page_size_sysctl, "QU",
+    "GB10: largest system memory page size offered to the RM, in bytes "
+    "(a power of two, PAGE_SIZE to 4 MiB)");
+
+static void
+nv_gb10_max_page_size_init(void *arg __unused)
+{
+    uint64_t v;
+
+    if (!TUNABLE_UINT64_FETCH("hw.nvidia_gb10_max_page_size", &v))
+        return;
+    if (!nv_gb10_max_page_size_ok(v)) {
+        printf("nvidia: hw.nvidia_gb10_max_page_size=%ju is not a power "
+            "of two from %ju to %ju bytes: ignored, the default stays; "
+            "set 4194304 in loader.conf\n", (uintmax_t)v,
+            (uintmax_t)PAGE_SIZE, (uintmax_t)NV_GB10_MAX_PAGE_SIZE_LIMIT);
+        return;
+    }
+    os_max_page_size = v;
+}
+SYSINIT(nv_gb10_max_page_size, SI_SUB_TUNABLES, SI_ORDER_ANY,
+    nv_gb10_max_page_size_init, NULL);
+#else
+NvU64 os_max_page_size = PAGE_SIZE;
+#endif
 NvU64 os_page_mask     = ~PAGE_MASK;
 NvU8  os_page_shift    = PAGE_SHIFT;
 
 NvBool os_cc_enabled = 0;
 NvBool os_cc_sev_snp_enabled = 0;
