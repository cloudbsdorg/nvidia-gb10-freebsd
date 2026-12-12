--- nvidia/nv-freebsd.h.orig
+++ nvidia/nv-freebsd.h
@@ -157,6 +157,7 @@ struct nvidia_alloc {
     struct {
         NvBool user     : 1;
         NvBool aliased  : 1;    /* nv_alias_pages(): pmap_mapdev'ed carveout */
+        NvBool fict_owned : 1;  /* aliased: we registered its fictitious vm_pages */
     } flags;
     vm_page_t *user_pages;
     void *import_priv;
