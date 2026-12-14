/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_record.c - one recording of one /dev/dri node by one identity, and the
 * identity-independent answers drm-golden(8) records first (Track #2381).
 */

#include "dg.h"
#include "nvidia-drm-ioctl.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define VERSION_NAME_MAX	128
#define VERSION_DATE_MAX	128
#define VERSION_DESC_MAX	256
#define UNIQUE_MAX		128

static struct djv *
result(int rc, int errnum)
{
	struct djv *obj = djv_obj();

	djv_put_int(obj, "rc", rc);
	djv_put_int(obj, "errno", errnum);
	djv_put_str(obj, "errno_name", dg_errno_name(errnum));
	return (obj);
}

struct djv *
dg_record_version(int fd, int *rc, int *errnum)
{
	char name[VERSION_NAME_MAX], date[VERSION_DATE_MAX];
	char desc[VERSION_DESC_MAX];
	struct drm_version version;
	struct djv *obj;
	int r;

	memset(&version, 0, sizeof(version));
	memset(name, 0, sizeof(name));
	memset(date, 0, sizeof(date));
	memset(desc, 0, sizeof(desc));
	version.name = name;
	version.name_len = sizeof(name);
	version.date = date;
	version.date_len = sizeof(date);
	version.desc = desc;
	version.desc_len = sizeof(desc);
	r = dg_ops_call(fd, DRM_IOCTL_VERSION, &version);
	*rc = r;
	*errnum = r < 0 ? errno : 0;
	obj = result(r, *errnum);
	djv_put_int(obj, "major", version.version_major);
	djv_put_int(obj, "minor", version.version_minor);
	djv_put_int(obj, "patch", version.version_patchlevel);
	djv_put_str(obj, "name", name);
	djv_put_str(obj, "date", date);
	djv_put_str(obj, "desc", desc);
	return (obj);
}

struct djv *
dg_record_unique(int fd, int *rc, int *errnum)
{
	struct drm_unique unique;
	char buf[UNIQUE_MAX];
	struct djv *obj;
	int r;

	memset(&unique, 0, sizeof(unique));
	memset(buf, 0, sizeof(buf));
	r = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	if (r == 0 && unique.unique_len > 0) {
		unique.unique = buf;
		unique.unique_len = sizeof(buf);
		r = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	}
	*rc = r;
	*errnum = r < 0 ? errno : 0;
	obj = result(r, *errnum);
	djv_put_uint(obj, "length", unique.unique_len);
	djv_put_str(obj, "unique", buf);
	return (obj);
}

struct djv *
dg_record_caps(int fd)
{
	static const uint64_t ids[] = {
		DRM_CAP_DUMB_BUFFER,
		DRM_CAP_VBLANK_HIGH_CRTC,
		DRM_CAP_DUMB_PREFERRED_DEPTH,
		DRM_CAP_DUMB_PREFER_SHADOW,
		DRM_CAP_PRIME,
		DRM_CAP_TIMESTAMP_MONOTONIC,
		DRM_CAP_ASYNC_PAGE_FLIP,
		DRM_CAP_CURSOR_WIDTH,
		DRM_CAP_CURSOR_HEIGHT,
		DRM_CAP_ADDFB2_MODIFIERS,
		DRM_CAP_PAGE_FLIP_TARGET,
		DRM_CAP_CRTC_IN_VBLANK_EVENT,
		DRM_CAP_SYNCOBJ,
		DRM_CAP_SYNCOBJ_TIMELINE,
		DRM_CAP_ATOMIC_ASYNC_PAGE_FLIP,
	};
	struct djv *array = djv_arr();
	size_t i;

	for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		struct drm_get_cap cap;
		struct djv *entry = djv_obj();
		int r;

		memset(&cap, 0, sizeof(cap));
		cap.capability = ids[i];
		r = dg_ops_call(fd, DRM_IOCTL_GET_CAP, &cap);
		djv_put_uint(entry, "id", ids[i]);
		djv_put_str(entry, "name", dg_cap_name(ids[i]));
		djv_put_int(entry, "rc", r);
		djv_put_int(entry, "errno", r < 0 ? errno : 0);
		djv_put_str(entry, "errno_name",
		    dg_errno_name(r < 0 ? errno : 0));
		djv_put_uint(entry, "value", cap.value);
		djv_put_bool(entry, "supported", r == 0 && cap.value != 0);
		djv_push(array, entry);
	}
	return (array);
}

struct djv *
dg_record_client_caps(int fd)
{
	static const uint64_t ids[] = {
		DRM_CLIENT_CAP_STEREO_3D,
		DRM_CLIENT_CAP_UNIVERSAL_PLANES,
		DRM_CLIENT_CAP_ATOMIC,
		DRM_CLIENT_CAP_ASPECT_RATIO,
		DRM_CLIENT_CAP_WRITEBACK_CONNECTORS,
		DRM_CLIENT_CAP_CURSOR_PLANE_HOTSPOT,
		DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE,
	};
	struct djv *array = djv_arr();
	size_t i;

	for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		struct drm_set_client_cap set;
		struct drm_nvidia_get_client_capability_params get;
		struct djv *entry = djv_obj();
		int sr, gr, serr, gerr;

		memset(&set, 0, sizeof(set));
		set.capability = ids[i];
		set.value = 1;
		sr = dg_ops_call(fd, DRM_IOCTL_SET_CLIENT_CAP, &set);
		serr = sr < 0 ? errno : 0;
		memset(&get, 0, sizeof(get));
		get.capability = ids[i];
		gr = dg_ops_call(fd, DRM_IOCTL_NVIDIA_GET_CLIENT_CAPABILITY, &get);
		gerr = gr < 0 ? errno : 0;
		djv_put_uint(entry, "id", ids[i]);
		djv_put_str(entry, "name", dg_client_cap_name(ids[i]));
		djv_put_int(entry, "set_rc", sr);
		djv_put_int(entry, "set_errno", serr);
		djv_put_str(entry, "set_errno_name", dg_errno_name(serr));
		djv_put_int(entry, "get_rc", gr);
		djv_put_int(entry, "get_errno", gerr);
		djv_put_str(entry, "get_errno_name", dg_errno_name(gerr));
		djv_put_uint(entry, "get_value", get.value);
		djv_push(array, entry);
	}
	return (array);
}

static struct djv *
record_session(int fd, int set_rc, int set_errno)
{
	struct drm_auth magic;
	struct djv *obj = djv_obj();
	struct djv *part;
	int r;

	memset(&magic, 0, sizeof(magic));
	r = dg_ops_call(fd, DRM_IOCTL_GET_MAGIC, &magic);
	djv_put(obj, "set_master", result(set_rc, set_errno));
	part = result(r, r < 0 ? errno : 0);
	djv_put(obj, "get_magic", part);
	memset(&magic, 0, sizeof(magic));
	r = dg_ops_call(fd, DRM_IOCTL_AUTH_MAGIC, &magic);
	djv_put(obj, "auth_magic", result(r, r < 0 ? errno : 0));
	r = dg_ops_call(fd, DRM_IOCTL_DROP_MASTER, NULL);
	djv_put(obj, "drop_master", result(r, r < 0 ? errno : 0));
	return (obj);
}

struct djv *
dg_record_identity(struct dg_ctx *ctx, const struct dg_node_ref *node,
    unsigned uid, int granted)
{
	struct dg_graph_ids ids;
	struct djv *obj = djv_obj();
	struct djv *open_obj, *unavailable;
	struct djv *version, *unique, *caps, *client_caps;
	struct djv *graph, *dumb, *nvidia, *legacy, *flip, *session;
	int fd, rc, errnum, set_rc, set_errno;

	memset(&ids, 0, sizeof(ids));
	djv_put_str(obj, "name", dg_identity_name(ctx->identity));
	djv_put_uint(obj, "uid", uid);
	djv_put_bool(obj, "granted", granted);

	fd = ctx->ops->open(node->path);
	errnum = fd < 0 ? errno : 0;
	open_obj = result(fd < 0 ? -1 : 0, errnum);
	djv_put(obj, "open", open_obj);
	if (fd < 0) {
		unavailable = djv_obj();
		djv_put_str(unavailable, "reason", "open-failed");
		djv_put_int(unavailable, "errno", errnum);
		djv_put_str(unavailable, "errno_name", dg_errno_name(errnum));
		djv_put(obj, "unavailable", unavailable);
		djv_put_null(obj, "version");
		djv_put_null(obj, "unique");
		djv_put_arr(obj, "caps");
		djv_put_arr(obj, "client_caps");
		djv_put_null(obj, "resources");
		djv_put_arr(obj, "dumb");
		djv_put_arr(obj, "nvidia");
		djv_put_arr(obj, "legacy");
		djv_put_null(obj, "flip");
		djv_put_null(obj, "session");
		return (obj);
	}
	djv_put_null(obj, "unavailable");

	version = dg_record_version(fd, &rc, &errnum);
	djv_put(obj, "version", version);
	unique = dg_record_unique(fd, &rc, &errnum);
	djv_put(obj, "unique", unique);
	caps = dg_record_caps(fd);
	djv_put(obj, "caps", caps);
	client_caps = dg_record_client_caps(fd);
	djv_put(obj, "client_caps", client_caps);

	set_rc = dg_ops_call(fd, DRM_IOCTL_SET_MASTER, NULL);
	set_errno = set_rc < 0 ? errno : 0;

	graph = dg_record_graph(fd, &ids);
	djv_put(obj, "resources", graph);
	dumb = dg_record_dumb(fd);
	djv_put(obj, "dumb", dumb);
	nvidia = dg_record_nvidia(fd, &ids, ctx->modeset);
	djv_put(obj, "nvidia", nvidia);
	legacy = dg_record_legacy(fd);
	djv_put(obj, "legacy", legacy);
	flip = dg_record_flip(fd, &ids);
	djv_put(obj, "flip", flip);

	session = record_session(fd, set_rc, set_errno);
	djv_put(obj, "session", session);
	ctx->ops->close(fd);
	return (obj);
}
