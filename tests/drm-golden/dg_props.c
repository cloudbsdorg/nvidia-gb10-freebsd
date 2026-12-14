/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_props.c - properties and blobs of the object graph, for drm-golden(8)
 * (Track #2381).  A property is recorded with its type, flags, values and enum
 * entries; every blob an object or a property names is read once and recorded
 * with its length and bytes.
 */

#include "dg.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int
blobset_grow(struct dg_blobset *bs)
{
	int cap = bs->cap == 0 ? 8 : bs->cap * 2;
	uint32_t *id = realloc(bs->id, (size_t)cap * sizeof(*id));
	uint32_t *len;
	unsigned char **data;

	if (id == NULL)
		return (-1);
	bs->id = id;
	len = realloc(bs->len, (size_t)cap * sizeof(*len));
	if (len == NULL)
		return (-1);
	bs->len = len;
	data = realloc(bs->data, (size_t)cap * sizeof(*data));
	if (data == NULL)
		return (-1);
	bs->data = data;
	bs->cap = cap;
	return (0);
}

/* The length the driver names for a blob, or -1. */
static int
blob_length(int fd, uint32_t blob_id, struct drm_mode_get_blob *blob)
{
	memset(blob, 0, sizeof(*blob));
	blob->blob_id = blob_id;
	if (dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPBLOB, blob) < 0)
		return (-1);
	if (blob->length > DG_BLOB_LIMIT) {
		dg_refuse("a blob", blob->length, DG_BLOB_LIMIT);
		return (-1);
	}
	return (0);
}

int
dg_blob_fetch(struct dg_blobset *bs, int fd, uint32_t blob_id)
{
	struct drm_mode_get_blob blob;
	unsigned char *data;
	uint32_t room;
	int i;

	for (i = 0; i < bs->n; i++)
		if (bs->id[i] == blob_id)
			return (0);
	if (blob_length(fd, blob_id, &blob) != 0)
		return (-1);
	room = blob.length;
	data = calloc(room > 0 ? room : 1, 1);
	if (data == NULL || (bs->n == bs->cap && blobset_grow(bs) != 0)) {
		free(data);
		dg_out_of_memory("a blob");
		return (-1);
	}
	blob.data = (uint64_t)(uintptr_t)data;
	if (dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPBLOB, &blob) < 0 ||
	    blob.length > room) {
		if (blob.length > room)
			dg_changed("a blob", room, blob.length);
		free(data);
		return (-1);
	}
	bs->id[bs->n] = blob_id;
	bs->len[bs->n] = blob.length;
	bs->data[bs->n++] = data;
	return (0);
}

struct djv *
dg_blob_json(const struct dg_blobset *bs, uint32_t blob_id)
{
	struct djv *obj;
	char *hex;
	int i;

	for (i = 0; i < bs->n; i++) {
		if (bs->id[i] != blob_id)
			continue;
		hex = malloc((size_t)bs->len[i] * 2 + 1);
		if (hex == NULL)
			return (NULL);
		obj = djv_obj();
		djv_put_uint(obj, "id", bs->id[i]);
		djv_put_uint(obj, "length", bs->len[i]);
		dg_hex(bs->data[i], bs->len[i], hex, (size_t)bs->len[i] * 2 + 1);
		djv_put_str(obj, "hex", hex);
		free(hex);
		return (obj);
	}
	return (NULL);
}

struct djv *
dg_blobs_json(const struct dg_blobset *bs)
{
	struct djv *array = djv_arr();
	int i;

	for (i = 0; i < bs->n; i++)
		djv_push(array, dg_blob_json(bs, bs->id[i]));
	return (array);
}

/* The array of {id, value} properties recorded in an object ENTRY, or NULL. */
struct djv *
dg_entry_props(const struct djv *entry)
{
	struct djv *props = djv_get(entry, "props");

	return (props != NULL && props->type == DJV_ARR ? props : NULL);
}

/*
 * Whether the property recorded in ENTRY (an {id, value} object) is named
 * NAME; when it is, its value is a blob id, returned in *BLOB_ID.
 */
int
dg_property_blob(int fd, const struct djv *entry, const char *name,
    uint32_t *blob_id)
{
	struct drm_mode_get_property prop;

	memset(&prop, 0, sizeof(prop));
	prop.prop_id = (uint32_t)djv_get_uint(entry, "id");
	if (dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPERTY, &prop) < 0)
		return (-1);
	if (strcmp(prop.name, name) != 0)
		return (-1);
	*blob_id = (uint32_t)djv_get_uint(entry, "value");
	return (0);
}

void
dg_record_in_formats(int fd, struct dg_blobset *bs, struct djv *planes)
{
	size_t i, j;

	for (i = 0; i < planes->u.arr.n; i++) {
		struct djv *plane = planes->u.arr.v[i];
		struct djv *props = dg_entry_props(plane);

		if (props == NULL)
			continue;
		for (j = 0; j < props->u.arr.n; j++) {
			struct drm_format_modifier_blob head;
			struct djv *obj, *fmt_json, *mod_json;
			uint32_t blob_id;
			size_t k;
			int at = -1;

			if (dg_property_blob(fd, props->u.arr.v[j], "IN_FORMATS",
			    &blob_id) != 0)
				continue;
			if (dg_blob_fetch(bs, fd, blob_id) != 0)
				continue;
			obj = djv_obj();
			djv_put_uint(obj, "blob_id", blob_id);
			djv_put(obj, "blob", dg_blob_json(bs, blob_id));
			for (k = 0; k < (size_t)bs->n; k++)
				if (bs->id[k] == blob_id)
					at = (int)k;
			if (at < 0 || bs->len[at] < sizeof(head)) {
				djv_put_bool(obj, "parsed", 0);
				djv_put(plane, "in_formats", obj);
				continue;
			}
			memcpy(&head, bs->data[at], sizeof(head));
			djv_put_bool(obj, "parsed", 1);
			djv_put_uint(obj, "version", head.version);
			djv_put_uint(obj, "flags", head.flags);
			djv_put_uint(obj, "count_formats", head.count_formats);
			fmt_json = djv_put_arr(obj, "formats");
			for (k = 0; k < head.count_formats; k++) {
				uint32_t fourcc;

				if (head.formats_offset + (k + 1) * 4 >
				    bs->len[at])
					break;
				memcpy(&fourcc, bs->data[at] +
				    head.formats_offset + k * 4, 4);
				djv_push(fmt_json, djv_uint(fourcc));
			}
			djv_put_uint(obj, "count_modifiers",
			    head.count_modifiers);
			mod_json = djv_put_arr(obj, "modifiers");
			for (k = 0; k < head.count_modifiers; k++) {
				struct drm_format_modifier mod;
				struct djv *m;

				if (head.modifiers_offset +
				    (k + 1) * sizeof(mod) > bs->len[at])
					break;
				memcpy(&mod, bs->data[at] +
				    head.modifiers_offset + k * sizeof(mod),
				    sizeof(mod));
				m = djv_obj();
				djv_put_uint(m, "formats", mod.formats);
				djv_put_uint(m, "offset", mod.offset);
				djv_put_uint(m, "modifier", mod.modifier);
				djv_push(mod_json, m);
			}
			djv_put(plane, "in_formats", obj);
		}
	}
}

/* One property as the driver describes it, in arrays sized from its counts. */
struct prop_fetch {
	struct drm_mode_get_property	prop;
	uint64_t			*values;
	void				*extra;
	int				rc;
	int				errnum;
};

/* How the enum_blob area of a property is laid out, by its type. */
static int
prop_has_enums(uint32_t flags)
{
	return ((flags & (DRM_MODE_PROP_ENUM | DRM_MODE_PROP_BITMASK)) != 0);
}

static size_t
prop_extra_elem(uint32_t flags)
{
	return (prop_has_enums(flags) ? sizeof(struct drm_mode_property_enum) :
	    sizeof(uint32_t));
}

static void
prop_fetch_free(struct prop_fetch *pf)
{
	free(pf->values);
	free(pf->extra);
	pf->values = pf->extra = NULL;
}

/* The query pass and the fetch pass; the counts of the second must be the first's. */
static int
prop_fetch(int fd, uint32_t id, struct prop_fetch *pf)
{
	struct drm_mode_get_property *p = &pf->prop;
	uint32_t nvalues, nextra, flags;

	memset(pf, 0, sizeof(*pf));
	p->prop_id = id;
	pf->rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPERTY, p);
	pf->errnum = pf->rc < 0 ? errno : 0;
	if (pf->rc < 0)
		return (-1);
	nvalues = p->count_values;
	nextra = p->count_enum_blobs;
	flags = p->flags;
	pf->values = dg_counted(nvalues, sizeof(uint64_t), "property values");
	pf->extra = dg_counted(nextra, prop_extra_elem(p->flags),
	    "property enum entries");
	if (pf->values == NULL || pf->extra == NULL)
		return (-1);
	p->values_ptr = (uint64_t)(uintptr_t)pf->values;
	p->enum_blob_ptr = (uint64_t)(uintptr_t)pf->extra;
	pf->rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPERTY, p);
	pf->errnum = pf->rc < 0 ? errno : 0;
	if (pf->rc == 0 && (p->count_values > nvalues ||
	    p->count_enum_blobs > nextra || p->flags != flags)) {
		dg_changed("a property", nvalues, p->count_values);
		return (-1);
	}
	return (0);
}

/* The entries of an enum or bitmask property: value and name. */
static void
put_enums(struct djv *entry, const struct prop_fetch *pf)
{
	const struct drm_mode_property_enum *e = pf->extra;
	struct djv *array = djv_put_arr(entry, "enum_blobs");
	uint32_t j;

	if (!prop_has_enums(pf->prop.flags))
		return;
	for (j = 0; j < pf->prop.count_enum_blobs; j++) {
		struct djv *item = djv_obj();

		djv_put_uint(item, "value", e[j].value);
		djv_put_str(item, "name", e[j].name);
		djv_push(array, item);
	}
}

/* The blob ids a blob-typed property names, each blob read and recorded. */
static void
put_blob_ids(struct djv *entry, int fd, struct dg_blobset *bs,
    const struct prop_fetch *pf)
{
	const uint32_t *ids = pf->extra;
	struct djv *array = djv_put_arr(entry, "blob_ids");
	uint32_t j;

	if ((pf->prop.flags & DRM_MODE_PROP_BLOB) == 0 ||
	    prop_has_enums(pf->prop.flags))
		return;
	for (j = 0; j < pf->prop.count_enum_blobs; j++) {
		djv_push(array, djv_uint(ids[j]));
		dg_blob_fetch(bs, fd, ids[j]);
	}
}

static void
put_property(struct djv *entry, int fd, struct dg_blobset *bs,
    const struct prop_fetch *pf)
{
	const struct drm_mode_get_property *p = &pf->prop;
	struct djv *vals;
	uint32_t j;

	djv_put_int(entry, "rc2", pf->rc);
	djv_put_int(entry, "errno2", pf->errnum);
	djv_put_str(entry, "name", p->name);
	djv_put_uint(entry, "flags", p->flags);
	djv_put_str(entry, "type", dg_prop_type_name(p->flags));
	djv_put_bool(entry, "immutable", (p->flags & DRM_MODE_PROP_IMMUTABLE) != 0);
	djv_put_bool(entry, "atomic", (p->flags & DRM_MODE_PROP_ATOMIC) != 0);
	djv_put_uint(entry, "count_values", p->count_values);
	djv_put_uint(entry, "count_enum_blobs", p->count_enum_blobs);
	vals = djv_put_arr(entry, "values");
	for (j = 0; j < p->count_values; j++) {
		djv_push(vals, djv_uint(pf->values[j]));
		if ((p->flags & DRM_MODE_PROP_BLOB) != 0)
			dg_blob_fetch(bs, fd, (uint32_t)pf->values[j]);
	}
	put_enums(entry, pf);
	put_blob_ids(entry, fd, bs, pf);
}

struct djv *
dg_record_properties(int fd, struct dg_blobset *bs, const struct dg_idset *ids)
{
	struct djv *array = djv_arr();
	struct prop_fetch pf;
	uint32_t i;

	for (i = 0; i < ids->n; i++) {
		struct djv *entry = djv_obj();
		int ok = prop_fetch(fd, ids->v[i], &pf);

		djv_put_uint(entry, "id", ids->v[i]);
		djv_put_int(entry, "rc", pf.rc);
		djv_put_int(entry, "errno", pf.errnum);
		djv_put_str(entry, "errno_name", dg_errno_name(pf.errnum));
		if (ok == 0)
			put_property(entry, fd, bs, &pf);
		prop_fetch_free(&pf);
		djv_push(array, entry);
	}
	return (array);
}
