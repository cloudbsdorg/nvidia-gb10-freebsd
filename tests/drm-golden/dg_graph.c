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

/* The ids of one kind of object, in an array sized from the first pass. */
struct resources {
	struct drm_mode_card_res	res;
	uint32_t			*fbs;
	uint32_t			*crtcs;
	uint32_t			*conns;
	uint32_t			*encs;
};

/* No list is usable: the counts name nothing a walk may index. */
static void
resources_clear_counts(struct resources *r)
{
	r->res.count_fbs = r->res.count_crtcs = 0;
	r->res.count_connectors = r->res.count_encoders = 0;
}

static void
resources_free(struct resources *r)
{
	free(r->fbs);
	free(r->crtcs);
	free(r->conns);
	free(r->encs);
	memset(r, 0, sizeof(*r));
}

/*
 * Allocate DST for COUNT entries of its type and point the ioctl's user
 * pointer PTR at it; true when it could be had.  Every list is tried, so
 * every list that was had is freed by the caller.
 */
#define COUNTED(dst, ptr, count, what)					\
	(((dst) = dg_counted((count), sizeof(*(dst)), (what))) != NULL &&	\
	    ((ptr) = (uint64_t)(uintptr_t)(dst), 1))

static int
resources_alloc(struct resources *r)
{
	struct drm_mode_card_res *res = &r->res;
	int ok = 1;

	ok &= COUNTED(r->fbs, res->fb_id_ptr, res->count_fbs, "framebuffers");
	ok &= COUNTED(r->crtcs, res->crtc_id_ptr, res->count_crtcs, "CRTCs");
	ok &= COUNTED(r->conns, res->connector_id_ptr, res->count_connectors,
	    "connectors");
	ok &= COUNTED(r->encs, res->encoder_id_ptr, res->count_encoders,
	    "encoders");
	return (ok ? 0 : -1);
}

/*
 * The query pass and the fetch pass of GETRESOURCES; 0, or -1 with rc/errno.
 * A list that could not be had leaves no counts, so no walk indexes it.
 */
static int
get_resources(int fd, struct resources *r, int *rc, int *errnum)
{
	struct drm_mode_card_res query;

	memset(r, 0, sizeof(*r));
	*rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETRESOURCES, &r->res);
	*errnum = *rc < 0 ? errno : 0;
	if (*rc < 0)
		return (-1);
	query = r->res;
	if (resources_alloc(r) != 0)
		goto refused;
	*rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETRESOURCES, &r->res);
	*errnum = *rc < 0 ? errno : 0;
	if (*rc < 0)
		goto failed;
	if (r->res.count_fbs > query.count_fbs ||
	    r->res.count_crtcs > query.count_crtcs ||
	    r->res.count_connectors > query.count_connectors ||
	    r->res.count_encoders > query.count_encoders) {
		dg_changed("the resources", query.count_crtcs,
		    r->res.count_crtcs);
		goto refused;
	}
	return (0);
refused:
	*rc = -1;
	*errnum = EOVERFLOW;
failed:
	resources_clear_counts(r);
	return (-1);
}

/* The id, the return value and the errno every object entry starts with. */
static void
put_header(struct djv *entry, uint32_t id, int rc)
{
	djv_put_uint(entry, "id", id);
	djv_put_int(entry, "rc", rc);
	djv_put_int(entry, "errno", rc < 0 ? errno : 0);
}

/*
 * The second pass of a list of u32 ids (connectors of a CRTC, formats of a
 * plane): size an array from the count the first pass returned, point *PTR at
 * it and ask again.  The array to free, or NULL when it could not be had; the
 * count in *COUNT is then the one the second pass returned.
 */
static uint32_t *
second_pass(int fd, unsigned long req, void *arg, uint64_t *ptr,
    uint32_t *count, const char *what)
{
	uint32_t n = *count;
	uint32_t *list = dg_counted(n, sizeof(*list), what);

	if (list == NULL || n == 0)
		return (list);
	*ptr = (uint64_t)(uintptr_t)list;
	if (dg_ops_call(fd, req, arg) != 0)
		*count = 0;
	else if (*count > n) {
		dg_changed(what, n, *count);
		*count = 0;
	}
	return (list);
}

/* The {id, value} pairs of an object's properties, and the ids into SET. */
static void
put_prop_pairs(struct djv *json, const uint32_t *ids, const uint64_t *values,
    uint32_t n, struct dg_idset *set)
{
	uint32_t j;

	for (j = 0; j < n; j++) {
		if (json != NULL) {
			struct djv *p = djv_obj();

			djv_put_uint(p, "id", ids[j]);
			djv_put_uint(p, "value", values[j]);
			djv_push(json, p);
		}
		dg_idset_add(set, ids[j]);
	}
}

/* The properties of one object by OBJ_GETPROPERTIES, in two passes. */
static void
record_obj_props(int fd, uint32_t type, uint32_t id, struct djv *json,
    struct dg_idset *set)
{
	struct drm_mode_obj_get_properties p;
	uint32_t *ids;
	uint64_t *values;
	uint32_t n;

	memset(&p, 0, sizeof(p));
	p.obj_id = id;
	p.obj_type = type;
	if (dg_ops_call(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &p) < 0)
		return;
	n = p.count_props;
	ids = dg_counted(n, sizeof(*ids), "object properties");
	values = dg_counted(n, sizeof(*values), "object property values");
	if (ids != NULL && values != NULL) {
		p.props_ptr = (uint64_t)(uintptr_t)ids;
		p.prop_values_ptr = (uint64_t)(uintptr_t)values;
		if (dg_ops_call(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &p) != 0)
			p.count_props = 0;
		if (p.count_props > n)
			dg_changed("an object's properties", n, p.count_props);
		else
			put_prop_pairs(json, ids, values, p.count_props, set);
	}
	free(ids);
	free(values);
}

/* The connectors a CRTC drives. */
static void
record_crtc_connectors(int fd, struct drm_mode_crtc *crtc, struct djv *json)
{
	uint32_t *conns = second_pass(fd, DRM_IOCTL_MODE_GETCRTC, crtc,
	    &crtc->set_connectors_ptr, &crtc->count_connectors,
	    "CRTC connectors");
	uint32_t j;

	for (j = 0; conns != NULL && j < crtc->count_connectors; j++)
		djv_push(json, djv_uint(conns[j]));
	free(conns);
}

static void
put_crtc_fields(struct djv *entry, const struct drm_mode_crtc *crtc)
{
	djv_put_uint(entry, "fb_id", crtc->fb_id);
	djv_put_uint(entry, "x", crtc->x);
	djv_put_uint(entry, "y", crtc->y);
	djv_put_uint(entry, "gamma_size", crtc->gamma_size);
	djv_put_uint(entry, "mode_valid", crtc->mode_valid);
	djv_put(entry, "mode", mode_json(&crtc->mode));
}

static void
record_crtc(int fd, uint32_t id, struct djv *entry, struct dg_graph_ids *gids,
    struct dg_idset *props)
{
	struct drm_mode_crtc crtc;
	int r;

	memset(&crtc, 0, sizeof(crtc));
	crtc.crtc_id = id;
	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCRTC, &crtc);
	put_header(entry, id, r);
	put_crtc_fields(entry, &crtc);
	record_crtc_connectors(fd, &crtc, djv_put_arr(entry, "connectors"));
	if (gids->have_crtc == 0 && r == 0 && crtc.mode_valid) {
		gids->have_crtc = 1;
		gids->crtc_id = id;
		gids->fb_id = crtc.fb_id;
		gids->have_fb = crtc.fb_id != 0;
	}
	record_obj_props(fd, DRM_MODE_OBJECT_CRTC, id, NULL, props);
}

static struct djv *
record_crtcs(int fd, const uint32_t *ids, uint32_t count,
    struct dg_graph_ids *gids, struct dg_idset *props)
{
	struct djv *array = djv_arr();
	uint32_t i;

	for (i = 0; i < count; i++) {
		struct djv *entry = djv_obj();

		record_crtc(fd, ids[i], entry, gids, props);
		djv_push(array, entry);
	}
	return (array);
}

static struct djv *
record_encoders(int fd, const uint32_t *ids, uint32_t count,
    struct dg_idset *props)
{
	struct djv *array = djv_arr();
	uint32_t i;

	for (i = 0; i < count; i++) {
		struct drm_mode_get_encoder enc;
		struct djv *entry = djv_obj();
		int r;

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
		record_obj_props(fd, DRM_MODE_OBJECT_ENCODER, ids[i], NULL,
		    props);
		djv_push(array, entry);
	}
	return (array);
}

/* The arrays of one connector, sized from its query pass. */
struct conn_lists {
	struct drm_mode_modeinfo	*modes;
	uint32_t			*encs;
	uint32_t			*pids;
	uint64_t			*pvals;
};

static void
conn_lists_free(struct conn_lists *l)
{
	free(l->modes);
	free(l->encs);
	free(l->pids);
	free(l->pvals);
	memset(l, 0, sizeof(*l));
}

static int
conn_lists_alloc(struct drm_mode_get_connector *c, struct conn_lists *l)
{
	int missing = !COUNTED(l->modes, c->modes_ptr, c->count_modes, "modes") +
	    !COUNTED(l->encs, c->encoders_ptr, c->count_encoders,
	    "connector encoders") +
	    !COUNTED(l->pids, c->props_ptr, c->count_props,
	    "connector properties") +
	    !COUNTED(l->pvals, c->prop_values_ptr, c->count_props,
	    "connector property values");

	return (missing != 0 ? -1 : 0);
}

/*
 * The query pass and the fetch pass of GETCONNECTOR; 0, or -1 with *ERRNUM.
 * The lists are usable only on 0; a list that could not be had, or that grew
 * between the passes, is an EOVERFLOW refusal.
 */
static int
get_connector(int fd, struct drm_mode_get_connector *c, struct conn_lists *l,
    int *errnum)
{
	struct drm_mode_get_connector query;
	int r;

	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCONNECTOR, c);
	*errnum = r < 0 ? errno : 0;
	if (r < 0)
		return (-1);
	query = *c;
	if (conn_lists_alloc(c, l) != 0)
		goto refused;
	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETCONNECTOR, c);
	*errnum = r < 0 ? errno : 0;
	if (r < 0)
		return (-1);
	if (c->count_modes > query.count_modes ||
	    c->count_encoders > query.count_encoders ||
	    c->count_props > query.count_props) {
		dg_changed("a connector", query.count_props, c->count_props);
		goto refused;
	}
	return (0);
refused:
	*errnum = EOVERFLOW;
	return (-1);
}

static void
put_connector_lists(struct djv *entry, const struct drm_mode_get_connector *c,
    const struct conn_lists *l, struct dg_idset *props)
{
	struct djv *modes_json = djv_put_arr(entry, "modes");
	struct djv *encs_json = djv_put_arr(entry, "encoders");
	uint32_t j;

	for (j = 0; j < c->count_modes; j++)
		djv_push(modes_json, mode_json(&l->modes[j]));
	for (j = 0; j < c->count_encoders; j++)
		djv_push(encs_json, djv_uint(l->encs[j]));
	put_prop_pairs(djv_put_arr(entry, "props"), l->pids, l->pvals,
	    c->count_props, props);
}

static void
put_connector_fields(struct djv *entry, const struct drm_mode_get_connector *c)
{
	djv_put_uint(entry, "type", c->connector_type);
	djv_put_str(entry, "type_name", dg_connector_type_name(c->connector_type));
	djv_put_uint(entry, "type_id", c->connector_type_id);
	djv_put_uint(entry, "encoder_id", c->encoder_id);
	djv_put_uint(entry, "connection", c->connection);
	djv_put_str(entry, "connection_name", dg_connection_name(c->connection));
	djv_put_uint(entry, "mm_width", c->mm_width);
	djv_put_uint(entry, "mm_height", c->mm_height);
	djv_put_uint(entry, "subpixel", c->subpixel);
}

static void
record_connector(int fd, uint32_t id, struct djv *entry,
    struct dg_graph_ids *gids, struct dg_idset *props)
{
	struct drm_mode_get_connector conn;
	struct conn_lists lists;
	int r, errnum;

	memset(&conn, 0, sizeof(conn));
	memset(&lists, 0, sizeof(lists));
	conn.connector_id = id;
	r = get_connector(fd, &conn, &lists, &errnum);
	djv_put_uint(entry, "id", id);
	djv_put_int(entry, "rc", r);
	djv_put_int(entry, "errno", errnum);
	djv_put_str(entry, "errno_name", dg_errno_name(errnum));
	put_connector_fields(entry, &conn);
	if (r == 0)
		put_connector_lists(entry, &conn, &lists, props);
	else {
		djv_put_arr(entry, "modes");
		djv_put_arr(entry, "encoders");
		djv_put_arr(entry, "props");
	}
	djv_put_null(entry, "edid");
	if (gids->have_connector == 0) {
		gids->have_connector = 1;
		gids->connector_id = id;
	}
	conn_lists_free(&lists);
}

static struct djv *
record_connectors(int fd, const uint32_t *ids, uint32_t count,
    struct dg_graph_ids *gids, struct dg_idset *props)
{
	struct djv *array = djv_arr();
	uint32_t i;

	for (i = 0; i < count; i++) {
		struct djv *entry = djv_obj();

		record_connector(fd, ids[i], entry, gids, props);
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

/* The pixel formats of one plane. */
static void
record_plane_formats(int fd, struct drm_mode_get_plane *plane, struct djv *json)
{
	uint32_t *formats = second_pass(fd, DRM_IOCTL_MODE_GETPLANE, plane,
	    &plane->format_type_ptr, &plane->count_format_types,
	    "plane formats");
	uint32_t j;

	for (j = 0; formats != NULL && j < plane->count_format_types; j++) {
		struct djv *f = djv_obj();

		djv_put_uint(f, "fourcc", formats[j]);
		djv_put_str(f, "name", dg_format_name(formats[j]));
		djv_push(json, f);
	}
	free(formats);
}

static void
put_plane_fields(struct djv *entry, const struct drm_mode_get_plane *plane)
{
	djv_put_uint(entry, "crtc_id", plane->crtc_id);
	djv_put_uint(entry, "fb_id", plane->fb_id);
	djv_put_uint(entry, "possible_crtcs", plane->possible_crtcs);
	djv_put_uint(entry, "gamma_size", plane->gamma_size);
}

static void
record_plane(int fd, uint32_t id, struct djv *entry, struct dg_idset *props)
{
	struct drm_mode_get_plane plane;
	int r;

	memset(&plane, 0, sizeof(plane));
	plane.plane_id = id;
	r = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANE, &plane);
	put_header(entry, id, r);
	put_plane_fields(entry, &plane);
	record_plane_formats(fd, &plane, djv_put_arr(entry, "formats"));
	record_obj_props(fd, DRM_MODE_OBJECT_PLANE, id,
	    djv_put_arr(entry, "props"), props);
}

static struct djv *
record_planes(int fd, const uint32_t *ids, uint32_t count,
    struct dg_idset *props)
{
	struct djv *array = djv_arr();
	uint32_t i;

	for (i = 0; i < count; i++) {
		struct djv *entry = djv_obj();

		record_plane(fd, ids[i], entry, props);
		djv_push(array, entry);
	}
	return (array);
}

/* The plane ids, by the query pass and a fetch pass sized from it. */
static int
get_plane_ids(int fd, uint32_t **ids, uint32_t *count, int *rc)
{
	struct drm_mode_get_plane_res res;

	memset(&res, 0, sizeof(res));
	*ids = NULL;
	*count = 0;
	*rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res);
	if (*rc < 0)
		return (-1);
	*ids = dg_counted(res.count_planes, sizeof(uint32_t), "planes");
	if (*ids == NULL)
		return (-1);
	if (res.count_planes > 0) {
		uint32_t n = res.count_planes;

		res.plane_id_ptr = (uint64_t)(uintptr_t)*ids;
		*rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res);
		if (*rc >= 0 && res.count_planes > n)
			dg_changed("the planes", n, res.count_planes);
		if (*rc < 0 || res.count_planes > n)
			return (-1);
	}
	*count = res.count_planes;
	return (0);
}

/* The planes of the graph, with their IN_FORMATS blobs. */
static void
record_plane_graph(int fd, struct djv *obj, struct dg_blobset *bs,
    struct dg_idset *props)
{
	struct djv *planes_json;
	uint32_t *ids, count;
	int r;

	(void)get_plane_ids(fd, &ids, &count, &r);
	djv_put_int(obj, "planes_rc", r);
	djv_put_int(obj, "planes_errno", r < 0 ? errno : 0);
	djv_put_uint(obj, "count_planes", count);
	planes_json = record_planes(fd, ids, count, props);
	dg_record_in_formats(fd, bs, planes_json);
	djv_put(obj, "planes", planes_json);
	free(ids);
}

static void
put_resource_counts(struct djv *obj, const struct drm_mode_card_res *res,
    int rc, int errnum)
{
	djv_put_int(obj, "rc", rc < 0 ? -1 : 0);
	djv_put_int(obj, "errno", errnum);
	djv_put_str(obj, "errno_name", dg_errno_name(errnum));
	djv_put_uint(obj, "count_fbs", res->count_fbs);
	djv_put_uint(obj, "count_crtcs", res->count_crtcs);
	djv_put_uint(obj, "count_connectors", res->count_connectors);
	djv_put_uint(obj, "count_encoders", res->count_encoders);
	djv_put_uint(obj, "min_width", res->min_width);
	djv_put_uint(obj, "max_width", res->max_width);
	djv_put_uint(obj, "min_height", res->min_height);
	djv_put_uint(obj, "max_height", res->max_height);
}

/* The CRTCs, encoders and connectors named by the resources. */
static void
record_kms_objects(int fd, struct djv *obj, const struct resources *r,
    struct dg_graph_ids *ids, struct dg_blobset *bs, struct dg_idset *props)
{
	struct djv *conn_json;

	djv_put(obj, "crtcs", record_crtcs(fd, r->crtcs, r->res.count_crtcs,
	    ids, props));
	djv_put(obj, "encoders", record_encoders(fd, r->encs,
	    r->res.count_encoders, props));
	conn_json = record_connectors(fd, r->conns, r->res.count_connectors,
	    ids, props);
	record_edid(fd, bs, conn_json);
	djv_put(obj, "connectors", conn_json);
}

struct djv *
dg_record_graph(int fd, struct dg_graph_ids *ids)
{
	struct resources r;
	struct dg_blobset bs;
	struct dg_idset props;
	struct djv *obj = djv_obj();
	int rc, errnum;

	memset(&bs, 0, sizeof(bs));
	memset(&props, 0, sizeof(props));
	(void)get_resources(fd, &r, &rc, &errnum);
	put_resource_counts(obj, &r.res, rc, errnum);
	record_kms_objects(fd, obj, &r, ids, &bs, &props);
	record_plane_graph(fd, obj, &bs, &props);
	djv_put(obj, "properties", dg_record_properties(fd, &bs, &props));
	djv_put(obj, "blobs", dg_blobs_json(&bs));
	resources_free(&r);
	dg_idset_free(&props);
	dg_blobset_free(&bs);
	return (obj);
}
