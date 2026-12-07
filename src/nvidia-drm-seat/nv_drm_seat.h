/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_drm_seat.h - the DRM ioctls of nvidia-drm.ko that need the seat grant
 * (Track #2375).
 *
 * nvidia-drm.ko is a kernel-space client of NVKMS: the modeset core cannot
 * see which user is behind a DRM ioctl, so every display-changing request
 * that reached it was applied without a seat check.  nv_drm_ioctl() now
 * asks first: a command in the table below must pass the seat question
 * (the KAPI member cbsdSeatAllowed, judged on the credential of the calling
 * thread) or the ioctl returns -EPERM before drm_ioctl() looks at it.
 *
 * The table holds the commands that change what the screen shows.  Giving
 * up is never gated (DROP_MASTER, RMFB, GEM_CLOSE), and neither are the
 * module's own commits (they do not come through the ioctl entry point).
 * The atomic commit is gated whatever its flags: a test-only commit changes
 * nothing, but a caller without the seat learns nothing from the display
 * either, and reading the flags would copy user memory before the check.
 *
 * Other commands are not in the table yet: taking DRM master, the leases
 * and the NVIDIA permission ioctls wait for the master and delegation
 * rules, and reads of the scanout are gated where the buffer is handed out.
 *
 * The header is included by nvidia-drm-drv.c after the DRM and NVKMS KAPI
 * headers; the test compiles it in user space against the same headers.
 */
#ifndef _NV_DRM_SEAT_H_
#define _NV_DRM_SEAT_H_

/*
 * An ioctl word is the direction and the size of its argument, then the
 * group (the type) in bits 8 to 15 and the command number in bits 0 to 7.
 * The DRM core routes a call by group and number alone, so the gate does
 * too: a caller that sends the right number with another size or direction
 * word reaches the same handler and must meet the same check.
 */
#define NV_DRM_SEAT_IOCTL_KEY_MASK  0xffffu   /* group and number */

/* One gated DRM command and the seat operation it is asked as. */
struct nv_drm_seat_gate {
    unsigned int command;               /* the DRM_IOCTL_* constant */
    enum NvKmsKapiCbsdSeatOp op;
};

/* The commands that change what the screen shows. */
static const struct nv_drm_seat_gate nv_drm_seat_gates[] = {
    { DRM_IOCTL_MODE_SETCRTC,        NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_SETPLANE,       NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_CURSOR,         NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_CURSOR2,        NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_PAGE_FLIP,      NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_ATOMIC,         NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_SETPROPERTY,    NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_OBJ_SETPROPERTY, NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_SETGAMMA,       NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
    { DRM_IOCTL_MODE_DIRTYFB,        NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE },
};

#define NV_DRM_SEAT_GATE_COUNT \
    (sizeof(nv_drm_seat_gates) / sizeof(nv_drm_seat_gates[0]))

/* Is this command gated, and as which operation? */
static inline int
nv_drm_seat_gated(unsigned int cmd, enum NvKmsKapiCbsdSeatOp *op)
{
    unsigned int i;

    for (i = 0; i < NV_DRM_SEAT_GATE_COUNT; i++) {
        if ((nv_drm_seat_gates[i].command & NV_DRM_SEAT_IOCTL_KEY_MASK) ==
            (cmd & NV_DRM_SEAT_IOCTL_KEY_MASK)) {
            *op = nv_drm_seat_gates[i].op;
            return 1;
        }
    }
    return 0;
}

/*
 * Must this ioctl be refused?  A gated command is refused unless the seat
 * allows the calling thread; a table without the member (an nvidia-modeset
 * that predates it) refuses too: a gate that cannot ask stays shut.
 */
static inline int
nv_drm_seat_refuses(const struct NvKmsKapiFunctionsTable *kms,
                    unsigned int cmd)
{
    enum NvKmsKapiCbsdSeatOp op;

    if (!nv_drm_seat_gated(cmd, &op)) {
        return 0;
    }
    if (kms->cbsdSeatAllowed == NULL) {
        return 1;
    }
    return !kms->cbsdSeatAllowed(op);
}

#endif /* _NV_DRM_SEAT_H_ */
