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
#include <stdlib.h>
#include <string.h>

int
dg_blob_fetch(struct dg_blobset *bs, int fd, uint32_t blob_id)
{
	struct drm_mode_get_blob blob;
	int i, rc;

	for (i = 0; i < bs->n; i++)
		if (bs->id[i] == blob_id)
			return (0);
	if (bs->n >= DG_MAX_BLOBS)
		return (-1);
	memset(&blob, 0, sizeof(blob));
	blob.blob_id = blob_id;
	rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPBLOB, &blob);
	if (rc < 0)
		return (-1);
	blob.length = DG_BLOB_MAX;
	blob.data = (uint64_t)(uintptr_t)bs->data[bs->n];
	rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPBLOB, &blob);
	if (rc < 0)
		return (-1);
	bs->id[bs->n] = blob_id;
	bs->len[bs->n] = blob.length > DG_BLOB_MAX ? DG_BLOB_MAX : blob.length;
	bs->n++;
	return (0);
}

struct djv *
dg_blob_json(const struct dg_blobset *bs, uint32_t blob_id)
{
	char hex[DG_BLOB_MAX * 2 + 1];
	struct djv *obj;
	int i;

	for (i = 0; i < bs->n; i++) {
		if (bs->id[i] != blob_id)
			continue;
		obj = djv_obj();
		djv_put_uint(obj, "id", bs->id[i]);
		djv_put_uint(obj, "length", bs->len[i]);
		dg_hex(bs->data[i], bs->len[i], hex, sizeof(hex));
		djv_put_str(obj, "hex", hex);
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

struct djv *
dg_record_properties(int fd, struct dg_blobset *bs, const uint32_t *ids,
    int n)
{
	struct djv *array = djv_arr();
	int i, j;

	for (i = 0; i < n; i++) {
		struct drm_mode_get_property prop;
		struct drm_mode_property_enum enums[DG_MAX_PROPS];
		uint64_t values[DG_MAX_PROPS];
		struct djv *entry = djv_obj();
		struct djv *vals, *enums_json;
		int rc, errnum;

		memset(&prop, 0, sizeof(prop));
		memset(enums, 0, sizeof(enums));
		memset(values, 0, sizeof(values));
		prop.prop_id = ids[i];
		rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPERTY, &prop);
		errnum = rc < 0 ? errno : 0;
		djv_put_uint(entry, "id", ids[i]);
		djv_put_int(entry, "rc", rc);
		djv_put_int(entry, "errno", errnum);
		djv_put_str(entry, "errno_name", dg_errno_name(errnum));
		if (rc < 0) {
			djv_push(array, entry);
			continue;
		}
		if (prop.count_values > 0) {
			prop.values_ptr = (uint64_t)(uintptr_t)values;
			prop.count_values = DG_MAX_PROPS;
		}
		if (prop.count_enum_blobs > 0) {
			prop.enum_blob_ptr = (uint64_t)(uintptr_t)enums;
			prop.count_enum_blobs = DG_MAX_PROPS;
		}
		rc = dg_ops_call(fd, DRM_IOCTL_MODE_GETPROPERTY, &prop);
		errnum = rc < 0 ? errno : 0;
		djv_put_int(entry, "rc2", rc);
		djv_put_int(entry, "errno2", errnum);
		djv_put_str(entry, "name", prop.name);
		djv_put_uint(entry, "flags", prop.flags);
		djv_put_str(entry, "type", dg_prop_type_name(prop.flags));
		djv_put_bool(entry, "immutable",
		    (prop.flags & DRM_MODE_PROP_IMMUTABLE) != 0);
		djv_put_bool(entry, "atomic",
		    (prop.flags & DRM_MODE_PROP_ATOMIC) != 0);
		djv_put_uint(entry, "count_values", prop.count_values);
		djv_put_uint(entry, "count_enum_blobs", prop.count_enum_blobs);
		vals = djv_put_arr(entry, "values");
		for (j = 0; j < (int)prop.count_values && j < DG_MAX_PROPS; j++) {
			djv_push(vals, djv_uint(values[j]));
			if ((prop.flags & DRM_MODE_PROP_BLOB) != 0)
				dg_blob_fetch(bs, fd, (uint32_t)values[j]);
		}
		enums_json = djv_put_arr(entry, "enum_blobs");
		for (j = 0; j < (int)prop.count_enum_blobs && j < DG_MAX_PROPS;
		    j++) {
			struct djv *e = djv_obj();

			djv_put_uint(e, "value", enums[j].value);
			djv_put_str(e, "name", enums[j].name);
			djv_push(enums_json, e);
		}
		djv_push(array, entry);
	}
	return (array);
}
