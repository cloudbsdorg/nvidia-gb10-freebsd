/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _VT_SHARE_CORE_H_
#define _VT_SHARE_CORE_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/sbuf.h>
#else
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sbuf.h>
#endif

#define VSC_MAX_OUTPUTS		32
#define VSC_ID_MAX		64
#define VSC_ID_FIRMWARE		"efi/efifb"	/* the id of a firmware output with no PCI device */
#define VSC_CONNECTOR_LENGTH_MAX	31	/* connector names are 1 to 31 characters */
#define VSC_LIST_MAX		1024
#define VSC_CANVAS_MAX_WIDTH	4096
#define VSC_CANVAS_MAX_HEIGHT	2400
#define VSC_SCALE_MAX		4	/* the largest integer scale factor */

/* Bits per pixel of the formats an output may scan out, and bits in a byte. */
#define VSC_BPP_RGB16		16
#define VSC_BPP_RGB24		24
#define VSC_BPP_XRGB32		32
#define VSC_BYTE_BITS		8
#define VSC_RADIX		10	/* decimal text */
#define VSC_UINT_DIGITS		10	/* decimal digits of a 32 bit number */
#define VSC_SCALE_MIN		1	/* the smallest integer scale factor */
#define VSC_SCALE_TEXT_SIZE	2	/* one digit and the terminator */
#define VSC_CENTRE_DIVISOR	2	/* half the spare space on each side */
#define VSC_RGB24_BYTES		3	/* a packed 24 bit pixel */
#define VSC_NIBBLE_BITS		4
#define VSC_NIBBLE_MASK		0x0f
#define VSC_JSON_CONTROL_LIMIT	0x20	/* below this a JSON string escapes */
#define VSC_WORD_BITS		32	/* a packed pixel word */
#define VSC_BYTES_PER_PIXEL	(VSC_BPP_XRGB32 / VSC_BYTE_BITS)
/* Compile-time check (C99, the header is also built by host tests); the name
 * says what broke: XRGB32 must fill the 32 bit pixel word. */
typedef char vsc_xrgb32_fills_word[(VSC_BPP_XRGB32 == VSC_WORD_BITS) ? 1 : -1];
#define VSC_XRGB_RED_SHIFT	16	/* the canvas pixel is XRGB8888 */
#define VSC_XRGB_GREEN_SHIFT	8
#define VSC_XRGB_BLUE_SHIFT	0

/* Words of the output state (the status JSON and the state field). */
#define VSC_STATE_IDLE		"idle"
#define VSC_STATE_LIVE		"live"
#define VSC_STATE_PARKED	"parked"
#define VSC_STATE_RETIRED	"retired"
#define VSC_STATE_FAILED	"failed"
#define VSC_STATE_ABSENT	"absent"
#define VSC_PRIMARY_FIRMWARE	"firmware"

#include "vt_share_abi.h"

#define VT_SHARE_VERSION_MAJOR	1
#define VT_SHARE_VERSION_MINOR	0
#define VT_SHARE_VERSION_PATCH	0
#define VT_SHARE_VERSION_STRING	"1.0.0"

enum vsc_mode {
	VSC_MODE_ALL,
	VSC_MODE_PRIMARY,
	VSC_MODE_LIST
};

enum vsc_canvas_kind {
	VSC_CANVAS_AUTO,
	VSC_CANVAS_PRIMARY,
	VSC_CANVAS_FIXED
};

struct vsc_canvas_req {
	int kind;
	uint32_t w, h;
};

struct vsc_config {
	enum vsc_mode mode;
	char outputs[VSC_MAX_OUTPUTS][VSC_ID_MAX];
	unsigned int noutputs;
	char primary[VSC_ID_MAX];
	unsigned int scale;
	struct vsc_canvas_req canvas;
};

struct vsc_output {
	char id[VSC_ID_MAX];
	char provider[16];
	int registered;
	int firmware;
	int retired;
	int parked;
	int failed;
	char reason[96];
	uint32_t width, height, bpp, stride;
	uint32_t roff, goff, boff;
	uint32_t rlen, glen, blen;
	const void *dev_key;
	int firmware_gpu;
	int connector_order;
	char memattr[16];
	int verified;
	int selected;
	int primary;
	uint32_t scale;
	int32_t off_x, off_y;
	char state[12];
};

typedef void (*vsc_absent_cb)(const char *id);

/*
 * The unload gate.  Event paths queue work through vsc_gate_submit, which
 * tests the flag and queues under the caller's lock; the unload closes the
 * gate under the same lock before it drains the queue, so no event can queue
 * work behind the drain (a flag read outside the lock leaves that window).
 * A refusal is counted: vsc_gate_open returns how many, so a refused unload
 * can replay what it dropped.  The callers run in thread context (the lock
 * is a sleep mutex).  A gate that was never initialised refuses everything.
 * The lock is never destroyed by the unload: a producer that already left
 * the gate's tests must still be able to take it.
 */
#define VSC_GATE_REFUSED_MAX	((unsigned int)~0U)
struct vsc_gate_ops {
	void	(*lock)(void *ctx);
	void	(*unlock)(void *ctx);
	void	(*enqueue)(void *work);
};
struct vsc_gate {
	const struct vsc_gate_ops *ops;
	void *ctx;
	int closed;
	unsigned int refused;	/* submissions refused while closed */
};
/*
 * Giving the vt backend back is the unload's point of no return: it runs
 * first, and its failure (EBUSY while vt(4) still draws through us) refuses
 * the unload before anything is freed.  0 when the backend was not held.
 */
int vsc_backend_release(int held, int (*release)(void *), void *arg);
void vsc_gate_init(struct vsc_gate *gate, const struct vsc_gate_ops *ops,
    void *ctx);
void vsc_gate_close(struct vsc_gate *gate);
unsigned int vsc_gate_open(struct vsc_gate *gate);
int vsc_gate_closed(struct vsc_gate *gate);
int vsc_gate_submit(struct vsc_gate *gate, void *work);

int vsc_version_parse(const char *s, uint32_t *maj, uint32_t *min,
    uint32_t *pat);
int vsc_id_valid(const char *id);
int vsc_connector_name_valid(const char *name);
int vsc_connector_char(char c);
int vsc_decimal(const char *start, const char *end, uint32_t maximum,
    uint32_t *value);

void vsc_config_default(struct vsc_config *cfg);
int vsc_parse_mode(struct vsc_config *cfg, const char *text);
const char *vsc_first_bad_output(const char *text, char *item, size_t size);
int vsc_fb_alignment(uintptr_t vbase, uint32_t stride, uint32_t bpp);
int vsc_parse_outputs(struct vsc_config *cfg, const char *text);
int vsc_parse_primary(struct vsc_config *cfg, const char *text);
int vsc_parse_scale(struct vsc_config *cfg, const char *text);
int vsc_parse_canvas(struct vsc_config *cfg, const char *text);
int vsc_format_mode(const struct vsc_config *cfg, char *buffer, size_t size);
int vsc_format_outputs(const struct vsc_config *cfg, char *buffer, size_t size);
int vsc_format_primary(const struct vsc_config *cfg, char *buffer, size_t size);
int vsc_format_scale(const struct vsc_config *cfg, char *buffer, size_t size);
int vsc_format_canvas(const struct vsc_config *cfg, char *buffer, size_t size);

int vsc_select(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n);
int vsc_absent(const struct vsc_config *cfg, const struct vsc_output *outs,
    unsigned int n, vsc_absent_cb cb);
int vsc_layout(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n, uint32_t *cw, uint32_t *ch, uint32_t max_w,
    uint32_t max_h);

uint32_t vsc_convert(const struct vsc_output *o, uint32_t xrgb);
struct vsc_canvas {
	const uint32_t *pixels;	/* XRGB8888, w * h */
	uint32_t w, h;
};

struct vsc_rect {
	uint32_t x, y, w, h;
};

struct vsc_store_ops {
	void (*store32)(uintptr_t, uint32_t);
	void (*store16)(uintptr_t, uint16_t);
	void (*store8)(uintptr_t, uint8_t);
};

void vsc_blit(const struct vsc_output *o, uintptr_t obase,
    const struct vsc_canvas *canvas, const struct vsc_rect *rect,
    const struct vsc_store_ops *ops);
void vsc_fill(const struct vsc_output *o, uintptr_t obase, uint32_t pixel_xrgb,
    const struct vsc_store_ops *ops);

int vsc_status_json(struct sbuf *sb, const struct vsc_config *cfg,
    const struct vsc_output *outs, unsigned int n, uint32_t cw, uint32_t ch,
    const char *const *absent, unsigned int nabsent);

#endif
