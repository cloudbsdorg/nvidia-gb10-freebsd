--- nvidia-modeset/nvidia-modeset-freebsd.c.orig
+++ nvidia-modeset/nvidia-modeset-freebsd.c
@@ -42,14 +42,15 @@
 #include "nvmisc.h"
 #define NVRM
 #include "nv.h"
 #include "nv-freebsd.h"
 #undef NVRM
 
 #include "nv-retpoline.h"
+#include "nvga_nodes.h"		/* the mode and the group of the RM nodes (gb10) */
 
 /*
  * This option decides if nvidia-modeset.ko will be built with support
  * for Linux or Linux 32-bit (FreeBSD/amd64) compatibility.  This
  * makes nvidia-modeset.ko dependent on linux.ko; if you don't need
  * Linux compatibility, then you can safely unset this flag.
  */
