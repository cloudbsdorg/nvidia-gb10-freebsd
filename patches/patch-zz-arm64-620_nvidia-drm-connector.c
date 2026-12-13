--- nvidia-drm/nvidia-drm-connector.c.orig
+++ nvidia-drm/nvidia-drm-connector.c
@@ -469,7 +469,7 @@ static int nv_drm_connector_atomic_set_property(
             NV_DRM_DEV_LOG_INFO(
                 nv_dev,
                 "allmMode=%llu requires allm capability. Display is not ALLM-capable",
-                val);
+                (unsigned long long)val);
             return -EINVAL;
         }
         nv_connector_state->allmMode = (enum nv_drm_allm_mode) val;
