/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_drm_seat_scanout.h - who may read back a scanned-out buffer
 * (Track #2375).
 *
 * The pixels of a buffer the atomic update has shown (cbsdScanout in
 * struct nv_drm_gem_object) are the screen of the session that owns the
 * display.  Every way to read them out of the DRM object asks the seat
 * about the calling thread: mmap, PRIME export, the two GEM export ioctls
 * and a handle to the object.  The gates sit on the DRM object and the file
 * operations, not in the memory below, so they hold for whatever memory
 * manager serves the object.  A table without the seat member refuses: a
 * gate that cannot ask stays shut.
 *
 * Included by the gem files of nvidia-drm.ko after the KAPI header; the
 * test compiles it in user space against the same header.
 */
#ifndef _NV_DRM_SEAT_SCANOUT_H_
#define _NV_DRM_SEAT_SCANOUT_H_

/* Must a read of an object, marked or not, be refused for this caller? */
static inline int
nv_drm_seat_scanout_refuses(const struct NvKmsKapiFunctionsTable *kms,
                            int marked)
{
    if (!marked) {
        return 0;
    }
    if (kms->cbsdSeatAllowed == NULL) {
        return 1;
    }
    return !kms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ);
}

#endif /* _NV_DRM_SEAT_SCANOUT_H_ */
