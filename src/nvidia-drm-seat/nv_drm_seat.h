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
 * Taking DRM master (SET_MASTER) is not gated: it takes no modeset ownership.
 * The first display write or delegation the seat allows to a DRM master
 * does (nv_drm_cbsd_take_display in nvidia-drm-drv.c), so a controller
 * (seatd, logind) that issues SET_MASTER for an ungranted user takes
 * nothing from the console.  Handing the display to another file (a lease,
 * the NVIDIA permission ioctls) is a delegation and meets the same check as
 * the write.  Reads of the scanout are gated where the buffer is handed out.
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

    /* Handing the display or a head to another file. */
    { DRM_IOCTL_MODE_CREATE_LEASE,   NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE },
    { DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS, NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE },
    { DRM_IOCTL_NVIDIA_REVOKE_PERMISSIONS, NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE },

    /* A CRC of a head is a read of its screen, whatever handle the caller holds. */
    { DRM_IOCTL_NVIDIA_GET_CRTC_CRC32,    NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ },
    { DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2, NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ },
};

#define NV_DRM_SEAT_GATE_COUNT \
    (sizeof(nv_drm_seat_gates) / sizeof(nv_drm_seat_gates[0]))

/*
 * Does a command the seat allowed take the display for its caller?  A
 * display write and a delegation do; a read of the scanout does not.
 */
static inline int
nv_drm_seat_takes_display(enum NvKmsKapiCbsdSeatOp op)
{
    return op == NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE ||
           op == NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE;
}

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

/*
 * A forced probe: GETCONNECTOR with count_modes zero from the DRM master
 * makes the core probe the connector.  Gated as a display write for that
 * caller; any other GETCONNECTOR is not.
 */
static inline int
nv_drm_seat_is_probe(unsigned int cmd)
{
    return (cmd & NV_DRM_SEAT_IOCTL_KEY_MASK) ==
           (DRM_IOCTL_MODE_GETCONNECTOR & NV_DRM_SEAT_IOCTL_KEY_MASK);
}

static inline int
nv_drm_seat_probe_refuses(const struct NvKmsKapiFunctionsTable *kms,
                          unsigned int cmd, unsigned int count_modes,
                          int is_master)
{
    if (!nv_drm_seat_is_probe(cmd) || count_modes != 0 || !is_master) {
        return 0;
    }
    if (kms->cbsdSeatAllowed == NULL) {
        return 1;
    }
    return !kms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE);
}

/* RMFB: removing a framebuffer; the driver looks at what it shows. */
static inline int
nv_drm_seat_is_rmfb(unsigned int cmd)
{
    return (cmd & NV_DRM_SEAT_IOCTL_KEY_MASK) ==
           (DRM_IOCTL_MODE_RMFB & NV_DRM_SEAT_IOCTL_KEY_MASK);
}

#endif /* _NV_DRM_SEAT_H_ */
