/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_event.c - the event stream of one page flip, for drm-golden(8)
 * (Track #2381).  nvidia-drm has no vblank interrupt; a flip completes on the
 * NVKMS FLIP_OCCURRED event and the core delivers it as a DRM vblank event, so
 * the fixture records exactly the event a client reads after one flip.
 */

#include "dg.h"

#include <errno.h>
#include <string.h>

#define FLIP_TIMEOUT_MS	2000
#define FLIP_USER_DATA	0x2381u
#define FLIP_WIDTH	64
#define FLIP_HEIGHT	64
#define FLIP_BPP	32

static struct djv *
event_json(const unsigned char *buf, size_t len)
{
	struct drm_event event;
	struct drm_event_vblank vblank;
	struct djv *obj = djv_obj();

	if (len < sizeof(event))
		return (obj);
	memcpy(&event, buf, sizeof(event));
	djv_put_uint(obj, "type", event.type);
	djv_put_str(obj, "type_name", dg_event_type_name(event.type));
	djv_put_uint(obj, "length", event.length);
	if (event.type == DRM_EVENT_VBLANK && len >= sizeof(vblank)) {
		memcpy(&vblank, buf, sizeof(vblank));
		djv_put_uint(obj, "user_data", vblank.user_data);
		djv_put_uint(obj, "sequence", vblank.sequence);
		djv_put_uint(obj, "tv_sec", vblank.tv_sec);
		djv_put_uint(obj, "tv_usec", vblank.tv_usec);
	}
	return (obj);
}

struct djv *
dg_record_flip(int fd, struct dg_graph_ids *ids)
{
	struct djv *obj = djv_obj();
	struct drm_mode_create_dumb create;
	struct drm_mode_fb_cmd2 fb;
	struct drm_mode_crtc_page_flip flip;
	struct drm_mode_destroy_dumb destroy;
	struct djv *events = djv_put_arr(obj, "events");
	unsigned char buf[sizeof(struct drm_event_vblank)];
	int rc, errnum, i;

	djv_put_uint(obj, "fb_id", 0);
	djv_put_int(obj, "flip_rc", -2);
	djv_put_int(obj, "flip_errno", 0);
	djv_put_str(obj, "flip_errno_name", "0");
	djv_put_bool(obj, "short_read", 0);
	djv_put_null(obj, "reason");
	if (!ids->have_crtc) {
		djv_put_bool(obj, "attempted", 0);
		djv_put_str(obj, "reason", "no-crtc-with-mode");
		return (obj);
	}
	djv_put_bool(obj, "attempted", 1);

	memset(&create, 0, sizeof(create));
	create.width = FLIP_WIDTH;
	create.height = FLIP_HEIGHT;
	create.bpp = FLIP_BPP;
	rc = dg_ops_call(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create);
	if (rc < 0) {
		djv_put_str(obj, "reason", "create-dumb-failed");
		djv_put_int(obj, "create_errno", errno);
		return (obj);
	}
	memset(&fb, 0, sizeof(fb));
	fb.width = create.width;
	fb.height = create.height;
	fb.pixel_format = DRM_FORMAT_XRGB8888;
	fb.handles[0] = create.handle;
	fb.pitches[0] = create.pitch;
	rc = dg_ops_call(fd, DRM_IOCTL_MODE_ADDFB2, &fb);
	if (rc < 0) {
		djv_put_str(obj, "reason", "addfb2-failed");
		djv_put_int(obj, "addfb2_errno", errno);
		return (obj);
	}
	djv_put_uint(obj, "fb_id", fb.fb_id);
	memset(&flip, 0, sizeof(flip));
	flip.crtc_id = ids->crtc_id;
	flip.fb_id = fb.fb_id;
	flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
	flip.user_data = FLIP_USER_DATA;
	rc = dg_ops_call(fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip);
	errnum = rc < 0 ? errno : 0;
	djv_put_int(obj, "flip_rc", rc);
	djv_put_int(obj, "flip_errno", errnum);
	djv_put_str(obj, "flip_errno_name", dg_errno_name(errnum));
	if (rc == 0) {
		for (i = 0; i < DG_MAX_EVENTS; i++) {
			long got;

			if (dg_ops_now->poll(fd, FLIP_TIMEOUT_MS) <= 0)
				break;
			got = dg_ops_now->read(fd, buf, sizeof(buf));
			if (got < (long)sizeof(struct drm_event)) {
				djv_put_bool(obj, "short_read", 1);
				break;
			}
			djv_push(events, event_json(buf, (size_t)got));
		}
	}
	dg_ops_call(fd, DRM_IOCTL_MODE_RMFB, &fb.fb_id);
	memset(&destroy, 0, sizeof(destroy));
	destroy.handle = create.handle;
	dg_ops_call(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
	return (obj);
}
