/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_graph.c - the object graph drm-golden(8) records: resources, CRTCs,
 * encoders, connectors (with EDID), planes (with formats and modifiers),
 * properties and blobs (Track #2381).
 */

#include "dg.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define PROP_NAME_MAX	32

static struct djv *
mode_json(const struct drm_mode_modeinfo *m)
{
	struct djv *obj = djv_obj();

	djv_put_uint(obj, "clock", m->clock);
	djv_put_uint(obj, "hdisplay", m->hdisplay);
	djv_put_uint(obj, "hsync_start", m->hsync_start);
	djv_put_uint(obj, "hsync_end", m->hsync_end);
	djv_put_uint(obj, "htotal", m->htotal);
	djv_put_uint(obj, "hskew", m->hskew);
	djv_put_uint(obj, "vdisplay", m->vdisplay);
	djv_put_uint(obj, "vsync_start", m->vsync_start);
	djv_put_uint(obj, "vsync_end", m->vsync_end);
	djv_put_uint(obj, "vtotal", m->vtotal);
	djv_put_uint(obj, "vscan", m->vscan);
	djv_put_uint(obj, "vrefresh", m->vrefresh);
	djv_put_uint(obj, "flags", m->flags);
	djv_put_uint(obj, "type", m->type);
	djv_put_str(obj, "name", m->name);
	return (obj);
}

static int
get_resources(int fd, struct drm_mode_card_res *res, uint32_t *fbs,
    uint32_t *crtcs, uint32_t *conns, uint32_t *encs, int *rc, int *errnum)
{
	int r;

	memset(res, 0, sizeof(*res));
	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETRESOURCES, res);
	if (r < 0) {
		*rc = r;
		*errnum = errno;
		return (-1);
	}
	if (res->count_fbs > 0) {
		res->fb_id_ptr = (uint64_t)(uintptr_t)fbs;
		res->count_fbs = DG_MAX_OBJECTS;
	}
	if (res->count_crtcs > 0) {
		res->crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
		res->count_crtcs = DG_MAX_OBJECTS;
	}
	if (res->count_connectors > 0) {
		res->connector_id_ptr = (uint64_t)(uintptr_t)conns;
		res->count_connectors = DG_MAX_OBJECTS;
	}
	if (res->count_encoders > 0) {
		res->encoder_id_ptr = (uint64_t)(uintptr_t)encs;
		res->count_encoders = DG_MAX_OBJECTS;
	}
	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETRESOURCES, res);
	*rc = r;
	*errnum = r < 0 ? errno : 0;
	return (r < 0 ? -1 : 0);
}

/* The id, the return value and the errno every object entry starts with. */
static void
put_header(struct djv *entry, uint32_t id, int rc)
{
	djv_put_uint(entry, "id", id);
	djv_put_int(entry, "rc", rc);
	djv_put_int(entry, "errno", rc < 0 ? errno : 0);
}

static void
add_prop(uint32_t *props, int *n, uint32_t id)
{
	int i;

	for (i = 0; i < *n; i++)
		if (props[i] == id)
			return;
	if (*n < DG_MAX_PROPS)
		props[(*n)++] = id;
}

static int
get_obj_props(int fd, uint32_t obj_type, uint32_t obj_id, uint32_t *ids,
    uint64_t *values, int max, int *count)
{
	struct drm_mode_obj_get_properties props;
	int r;

	memset(&props, 0, sizeof(props));
	props.obj_id = obj_id;
	props.obj_type = obj_type;
	r = dg_ops_call(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props);
	if (r < 0)
		return (-1);
	*count = (int)props.count_props;
	if (props.count_props > 0) {
		props.props_ptr = (uint64_t)(uintptr_t)ids;
		props.prop_values_ptr = (uint64_t)(uintptr_t)values;
		props.count_props = (uint32_t)max;
	}
	r = dg_ops_call(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props);
	if (r < 0)
		return (-1);
	if (*count > max)
		*count = max;
	return (0);
}

static struct djv *
record_crtcs(int fd, const uint32_t *ids, int count, struct dg_graph_ids *gids,
    uint32_t *props, int *nprops)
{
	struct djv *array = djv_arr();
	int i;

	for (i = 0; i < count; i++) {
		struct drm_mode_crtc crtc;
		uint32_t conns[DG_MAX_OBJECTS];
		uint64_t values[DG_MAX_PROPS];
		uint32_t pids[DG_MAX_PROPS];
		struct djv *entry = djv_obj();
		struct djv *conn_json;
		int r, np = 0, j;

		memset(&crtc, 0, sizeof(crtc));
		crtc.crtc_id = ids[i];
		r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCRTC, &crtc);
		put_header(entry, ids[i], r);
		djv_put_uint(entry, "fb_id", crtc.fb_id);
		djv_put_uint(entry, "x", crtc.x);
		djv_put_uint(entry, "y", crtc.y);
		djv_put_uint(entry, "gamma_size", crtc.gamma_size);
		djv_put_uint(entry, "mode_valid", crtc.mode_valid);
		djv_put(entry, "mode", mode_json(&crtc.mode));
		conn_json = djv_put_arr(entry, "connectors");
		if (crtc.count_connectors > 0) {
			memset(conns, 0, sizeof(conns));
			crtc.set_connectors_ptr = (uint64_t)(uintptr_t)conns;
			crtc.count_connectors = DG_MAX_OBJECTS;
			if (dg_ops_call(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) == 0)
				for (j = 0; j < (int)crtc.count_connectors &&
				    j < DG_MAX_OBJECTS; j++)
					djv_push(conn_json, djv_uint(conns[j]));
		}
		if (gids->have_crtc == 0 && r == 0 && crtc.mode_valid) {
			gids->have_crtc = 1;
			gids->crtc_id = ids[i];
			gids->fb_id = crtc.fb_id;
			if (crtc.fb_id != 0)
				gids->have_fb = 1;
		}
		if (get_obj_props(fd, DRM_MODE_OBJECT_CRTC, ids[i], pids, values,
		    DG_MAX_PROPS, &np) == 0)
			for (j = 0; j < np; j++)
				add_prop(props, nprops, pids[j]);
		djv_push(array, entry);
	}
	return (array);
}

static struct djv *
record_encoders(int fd, const uint32_t *ids, int count, uint32_t *props,
    int *nprops)
{
	struct djv *array = djv_arr();
	int i;

	for (i = 0; i < count; i++) {
		struct drm_mode_get_encoder enc;
		uint64_t values[DG_MAX_PROPS];
		uint32_t pids[DG_MAX_PROPS];
		struct djv *entry = djv_obj();
		int r, np = 0, j;

		memset(&enc, 0, sizeof(enc));
		enc.encoder_id = ids[i];
		r = dg_ops_call(fd, DRM_IOCTL_MODE_GETENCODER, &enc);
		put_header(entry, ids[i], r);
		djv_put_uint(entry, "type", enc.encoder_type);
		djv_put_str(entry, "type_name",
		    dg_encoder_type_name(enc.encoder_type));
		djv_put_uint(entry, "crtc_id", enc.crtc_id);
		djv_put_uint(entry, "possible_crtcs", enc.possible_crtcs);
		djv_put_uint(entry, "possible_clones", enc.possible_clones);
		if (get_obj_props(fd, DRM_MODE_OBJECT_ENCODER, ids[i], pids,
		    values, DG_MAX_PROPS, &np) == 0)
			for (j = 0; j < np; j++)
				add_prop(props, nprops, pids[j]);
		djv_push(array, entry);
	}
	return (array);
}

static struct djv *
record_connectors(int fd, const uint32_t *ids, int count,
    struct dg_graph_ids *gids, uint32_t *props, int *nprops)
{
	struct djv *array = djv_arr();
	int i, j;

	for (i = 0; i < count; i++) {
		struct drm_mode_get_connector conn;
		struct drm_mode_modeinfo modes[DG_MAX_MODES];
		uint32_t encs[DG_MAX_OBJECTS];
		uint32_t pids[DG_MAX_PROPS];
		uint64_t pvals[DG_MAX_PROPS];
		struct djv *entry = djv_obj();
		struct djv *modes_json, *encs_json, *props_json;
		int r, errnum;

		memset(&conn, 0, sizeof(conn));
		memset(modes, 0, sizeof(modes));
		memset(encs, 0, sizeof(encs));
		memset(pids, 0, sizeof(pids));
		memset(pvals, 0, sizeof(pvals));
		conn.connector_id = ids[i];
		conn.count_modes = 1;
		conn.modes_ptr = (uint64_t)(uintptr_t)modes;
		r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn);
		errnum = r < 0 ? errno : 0;
		if (r == 0) {
			conn.modes_ptr = (uint64_t)(uintptr_t)modes;
			conn.count_modes = DG_MAX_MODES;
			conn.encoders_ptr = (uint64_t)(uintptr_t)encs;
			conn.count_encoders = DG_MAX_OBJECTS;
			conn.props_ptr = (uint64_t)(uintptr_t)pids;
			conn.prop_values_ptr = (uint64_t)(uintptr_t)pvals;
			conn.count_props = DG_MAX_PROPS;
			r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn);
			errnum = r < 0 ? errno : 0;
		}
		djv_put_uint(entry, "id", ids[i]);
		djv_put_int(entry, "rc", r);
		djv_put_int(entry, "errno", errnum);
		djv_put_str(entry, "errno_name", dg_errno_name(errnum));
		djv_put_uint(entry, "type", conn.connector_type);
		djv_put_str(entry, "type_name",
		    dg_connector_type_name(conn.connector_type));
		djv_put_uint(entry, "type_id", conn.connector_type_id);
		djv_put_uint(entry, "encoder_id", conn.encoder_id);
		djv_put_uint(entry, "connection", conn.connection);
		djv_put_str(entry, "connection_name",
		    dg_connection_name(conn.connection));
		djv_put_uint(entry, "mm_width", conn.mm_width);
		djv_put_uint(entry, "mm_height", conn.mm_height);
		djv_put_uint(entry, "subpixel", conn.subpixel);
		modes_json = djv_put_arr(entry, "modes");
		for (j = 0; j < (int)conn.count_modes && j < DG_MAX_MODES; j++)
			djv_push(modes_json, mode_json(&modes[j]));
		encs_json = djv_put_arr(entry, "encoders");
		for (j = 0; j < (int)conn.count_encoders && j < DG_MAX_OBJECTS;
		    j++)
			djv_push(encs_json, djv_uint(encs[j]));
		props_json = djv_put_arr(entry, "props");
		for (j = 0; j < (int)conn.count_props && j < DG_MAX_PROPS; j++) {
			struct djv *p = djv_obj();

			djv_put_uint(p, "id", pids[j]);
			djv_put_uint(p, "value", pvals[j]);
			djv_push(props_json, p);
			add_prop(props, nprops, pids[j]);
		}
		djv_put_null(entry, "edid");
		if (gids->have_connector == 0)
			gids->have_connector = 1, gids->connector_id = ids[i];
		djv_push(array, entry);
	}
	return (array);
}

static void
record_edid(int fd, struct dg_blobset *bs, struct djv *connectors)
{
	size_t i, j;

	for (i = 0; i < connectors->u.arr.n; i++) {
		struct djv *conn = connectors->u.arr.v[i];
		struct djv *props = dg_entry_props(conn);

		if (props == NULL)
			continue;
		for (j = 0; j < props->u.arr.n; j++) {
			uint32_t blob_id;

			if (dg_property_blob(fd, props->u.arr.v[j], "EDID",
			    &blob_id) != 0)
				continue;
			if (dg_blob_fetch(bs, fd, blob_id) == 0)
				djv_put(conn, "edid",
				    dg_blob_json(bs, blob_id));
		}
	}
}

static struct djv *
record_planes(int fd, const uint32_t *ids, int count,
    uint32_t *props, int *nprops)
{
	struct djv *array = djv_arr();
	int i, j;

	for (i = 0; i < count; i++) {
		struct drm_mode_get_plane plane;
		uint32_t formats[DG_MAX_FORMATS];
		uint32_t pids[DG_MAX_PROPS];
		uint64_t pvals[DG_MAX_PROPS];
		struct djv *entry = djv_obj();
		struct djv *formats_json, *props_json;
		int r, np = 0;

		memset(&plane, 0, sizeof(plane));
		memset(formats, 0, sizeof(formats));
		memset(pids, 0, sizeof(pids));
		memset(pvals, 0, sizeof(pvals));
		plane.plane_id = ids[i];
		r = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANE, &plane);
		put_header(entry, ids[i], r);
		djv_put_uint(entry, "crtc_id", plane.crtc_id);
		djv_put_uint(entry, "fb_id", plane.fb_id);
		djv_put_uint(entry, "possible_crtcs", plane.possible_crtcs);
		djv_put_uint(entry, "gamma_size", plane.gamma_size);
		formats_json = djv_put_arr(entry, "formats");
		if (r == 0 && plane.count_format_types > 0) {
			plane.format_type_ptr = (uint64_t)(uintptr_t)formats;
			plane.count_format_types = DG_MAX_FORMATS;
			if (dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANE, &plane) == 0)
				for (j = 0; j < (int)plane.count_format_types &&
				    j < DG_MAX_FORMATS; j++) {
					struct djv *f = djv_obj();

					djv_put_uint(f, "fourcc", formats[j]);
					djv_put_str(f, "name",
					    dg_format_name(formats[j]));
					djv_push(formats_json, f);
				}
		}
		props_json = djv_put_arr(entry, "props");
		if (get_obj_props(fd, DRM_MODE_OBJECT_PLANE, ids[i], pids,
		    pvals, DG_MAX_PROPS, &np) == 0)
			for (j = 0; j < np; j++) {
				struct djv *p = djv_obj();

				djv_put_uint(p, "id", pids[j]);
				djv_put_uint(p, "value", pvals[j]);
				djv_push(props_json, p);
				add_prop(props, nprops, pids[j]);
			}
		djv_push(array, entry);
	}
	return (array);
}

struct djv *
dg_record_graph(int fd, struct dg_graph_ids *ids)
{
	struct drm_mode_card_res res;
	uint32_t fbs[DG_MAX_OBJECTS], crtcs[DG_MAX_OBJECTS];
	uint32_t conns[DG_MAX_OBJECTS], encs[DG_MAX_OBJECTS];
	uint32_t plane_ids[DG_MAX_OBJECTS];
	uint32_t props[DG_MAX_PROPS];
	struct dg_blobset *bs;
	struct djv *obj = djv_obj();
	int nprops = 0, rc = 0, errnum = 0;

	memset(&res, 0, sizeof(res));
	memset(fbs, 0, sizeof(fbs));
	memset(crtcs, 0, sizeof(crtcs));
	memset(conns, 0, sizeof(conns));
	memset(encs, 0, sizeof(encs));
	memset(plane_ids, 0, sizeof(plane_ids));
	memset(props, 0, sizeof(props));
	bs = calloc(1, sizeof(*bs));
	if (bs == NULL)
		return (obj);

	djv_put_int(obj, "rc", get_resources(fd, &res, fbs, crtcs, conns, encs,
	    &rc, &errnum));
	djv_put_int(obj, "errno", errnum);
	djv_put_str(obj, "errno_name", dg_errno_name(errnum));
	djv_put_uint(obj, "count_fbs", res.count_fbs);
	djv_put_uint(obj, "count_crtcs", res.count_crtcs);
	djv_put_uint(obj, "count_connectors", res.count_connectors);
	djv_put_uint(obj, "count_encoders", res.count_encoders);
	djv_put_uint(obj, "min_width", res.min_width);
	djv_put_uint(obj, "max_width", res.max_width);
	djv_put_uint(obj, "min_height", res.min_height);
	djv_put_uint(obj, "max_height", res.max_height);

	djv_put(obj, "crtcs", record_crtcs(fd, crtcs,
	    (int)res.count_crtcs > DG_MAX_OBJECTS ? DG_MAX_OBJECTS :
	    (int)res.count_crtcs, ids, props, &nprops));
	djv_put(obj, "encoders", record_encoders(fd, encs,
	    (int)res.count_encoders > DG_MAX_OBJECTS ? DG_MAX_OBJECTS :
	    (int)res.count_encoders, props, &nprops));
	{
		struct djv *conn_json = record_connectors(fd, conns,
		    (int)res.count_connectors > DG_MAX_OBJECTS ? DG_MAX_OBJECTS :
		    (int)res.count_connectors, ids, props, &nprops);

		record_edid(fd, bs, conn_json);
		djv_put(obj, "connectors", conn_json);
	}

	{
		struct drm_mode_get_plane_res plane_res;
		int r;

		memset(&plane_res, 0, sizeof(plane_res));
		r = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &plane_res);
		if (r == 0 && plane_res.count_planes > 0) {
			plane_res.plane_id_ptr = (uint64_t)(uintptr_t)plane_ids;
			plane_res.count_planes = DG_MAX_OBJECTS;
			r = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANERESOURCES,
			    &plane_res);
		}
		djv_put_int(obj, "planes_rc", r);
		djv_put_int(obj, "planes_errno", r < 0 ? errno : 0);
		djv_put_uint(obj, "count_planes",
		    r == 0 ? plane_res.count_planes : 0);
		{
			struct djv *planes_json;

			planes_json = record_planes(fd, plane_ids,
			    r == 0 && plane_res.count_planes <= DG_MAX_OBJECTS ?
			    (int)plane_res.count_planes : 0, props, &nprops);
			dg_record_in_formats(fd, bs, planes_json);
			djv_put(obj, "planes", planes_json);
		}
	}
	djv_put(obj, "properties",
	    dg_record_properties(fd, bs, props, nprops));
	djv_put(obj, "blobs", dg_blobs_json(bs));
	free(bs);
	return (obj);
}
