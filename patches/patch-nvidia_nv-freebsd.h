--- nvidia/nv-freebsd.h.orig
+++ nvidia/nv-freebsd.h
@@ -36,7 +36,9 @@
 #include <machine/resource.h>
 #include <machine/clock.h>
 #include <machine/bus.h>
+#if defined(__amd64__) || defined(__i386__)
 #include <machine/specialreg.h>
+#endif
 
 #include <sys/conf.h>
 #include <sys/rman.h>
