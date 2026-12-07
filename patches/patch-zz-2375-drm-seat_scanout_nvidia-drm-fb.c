--- nvidia-drm/nvidia-drm-fb.c.orig
+++ nvidia-drm/nvidia-drm-fb.c
@@ -120,6 +120,14 @@
         }
 
         nv_fb->base.obj[i] = &nv_gem->base;
+
+        /*
+         * CloudBSD (Track #2375): a buffer added as a framebuffer is a
+         * scanout buffer from now on, shown or not, so that a mapping made
+         * after this point needs the seat and nothing is left to protect at
+         * the first show.
+         */
+        nv_gem->cbsdScanout = NV_TRUE;
     }
 
      return nv_fb;
