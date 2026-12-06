/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _VT_SHARE_INTERNAL_H_
#define _VT_SHARE_INTERNAL_H_
#include <sys/param.h>
#include <sys/systm.h>
#include <machine/atomic.h>
#include <sys/bus.h>
#include <sys/epoch.h>
#include <sys/fbio.h>
#include <sys/font.h>
#include <sys/kassert.h>
#include <sys/kdb.h>
#include <sys/kernel.h>
#include <sys/linker.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/rman.h>
#include <sys/sbuf.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <machine/metadata.h>
#include <machine/vmparam.h>
#include <vm/vm.h>
#include <vm/pmap.h>
#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <dev/vt/vt.h>
#include <dev/vt/colors/vt_termcolors.h>
#include <dev/vt/hw/fb/vt_fb.h>
#include "vt_share_core.h"
#include "vt_share.h"

#define	VS_MAX_OUTPUTS		(VSC_MAX_OUTPUTS + 1)
#define	VS_TEXT_SIZE		VSC_LIST_MAX
#define	VS_CANVAS_DEPTH		24	/* colour bits of the canvas */
#define	VS_CANVAS_BPP		(VSC_BYTES_PER_PIXEL * NBBY)
#define	VS_CANVAS_CMAP_SIZE	16	/* the console's colour map */
#define	VS_CHANNEL_MAX		0xff	/* an 8 bit colour channel */
#define	VS_MEMATTR_WC		"WC"
#define	VS_MEMATTR_UC		"UC"
#define	VS_FIRMWARE_PROVIDER	"efifb"
#define	VS_FIRMWARE_RETIRED_REASON	"firmware output is retired"

/*
 * The parameter list of the vd_bitblt_bmp method, which vt(4) fixes (see
 * vd_bitblt_bmp_t in dev/vt/vt.h): a function cannot be defined through
 * that typedef, so the list is written once here.
 */
#define VS_BITBLT_BMP_PARAMS						\
    struct vt_device *vd, const struct vt_window *vw,			\
    const uint8_t *pattern, const uint8_t *mask, unsigned int width,	\
    unsigned int height, unsigned int x, unsigned int y,		\
    term_color_t fg, term_color_t bg

/* The configuration knob a sysctl handler serves (the handler's arg2). */
enum vs_knob {
	VS_KNOB_MODE,
	VS_KNOB_OUTPUTS,
	VS_KNOB_PRIMARY,
	VS_KNOB_SCALE,
	VS_KNOB_CANVAS
};

#if VSC_CANVAS_MAX_WIDTH != VT_FB_MAX_WIDTH || \
    VSC_CANVAS_MAX_HEIGHT != VT_FB_MAX_HEIGHT

#error "vt_share core and vt framebuffer canvas limits differ"
#endif

struct vt_share_output {
	struct vt_share_output_ops ops;
	void	*softc;
	device_t dev;
	uintptr_t vbase;
	int	parked;
	int	provider;
};

struct vt_share_live_entry {
	struct vsc_output core;
	struct vt_share_output *output;
};

struct vt_share_live_set {
	const uint32_t *canvas;
	uint32_t cw, ch;
	u_int count;
	struct vt_share_live_entry entries[];
};

struct vt_share_softc {
	struct fb_info vs_canvas; /* Must be first: vt_fb_* reads vd_softc as fb_info. */
	struct sx vs_lock;
	struct sysctl_ctx_list vs_sysctl;
	epoch_t vs_epoch;
	struct task vs_rebuild_task;
	struct vsc_config vs_config;
	struct vt_share_output *vs_handles[VS_MAX_OUTPUTS];
	struct vsc_output vs_core[VS_MAX_OUTPUTS];
	const char *vs_absent[VSC_MAX_OUTPUTS];
	u_int vs_noutputs;
	u_int vs_nproviders;
	u_int vs_nabsent;
	uint32_t vs_cw, vs_ch;
	struct vt_share_live_set *vs_live;
	struct vt_share_output vs_firmware;
	uintptr_t vs_firmware_mapping;
	size_t vs_firmware_mapping_size;
	int vs_firmware_active;
	int vs_firmware_retired;
	int vs_gop_present;
	int vs_gop_tried;
	int vs_backend_held;
	int vs_busy_logged;
	int vs_loaded;
};

extern struct vt_device *main_vd;

MALLOC_DECLARE(M_VT_SHARE);

/* Shared between the files of this module. */
extern struct vt_share_softc vs_softc;
extern struct mtx vs_gate_lock;
extern struct vsc_gate vs_gate;
void vs_rebuild_task(void *context, int pending);
void vs_blit_all(struct vt_share_softc *sc, int fill, uint32_t background, int force_panic);
extern struct vt_driver vt_share_driver;
void vs_unmap_firmware(struct vt_share_softc *sc);
void vs_forget_firmware(struct vt_share_softc *sc);
int vs_add_firmware(struct vt_share_softc *sc);
int vs_canvas_allocate(struct fb_info *info, uint32_t cw, uint32_t ch);
int vs_channel_valid(uint32_t offset, uint32_t length, uint32_t bpp);
int vs_bpp_valid(uint32_t bpp);
int vs_make_id(device_t dev, const char *connector, char *id, size_t size);
void vs_absent_cb(const char *id);
extern const struct vsc_gate_ops vs_gate_ops;
void vs_schedule_rebuild(void);
int vs_rebuild_locked(struct vt_share_softc *sc, const struct vsc_config *config, int redraw);
void vs_load_tunables(struct vt_share_softc *sc);
int vs_sysctl_init(struct vt_share_softc *sc);

#endif
