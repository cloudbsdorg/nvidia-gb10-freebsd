/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_json_diff.c - compare two JSON value trees by path for drm-golden(8)
 * compare (Track #2381).  Every difference prints its JSON path, so a later
 * phase can name the one answer that moved.
 */

#include "dg_json.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void
path_key(char *out, size_t outlen, const char *path, const char *key)
{
	size_t i, len;

	if (key[0] != '\0' && (isalpha((unsigned char)key[0]) || key[0] == '_')) {
		for (i = 1; key[i] != '\0'; i++)
			if (!isalnum((unsigned char)key[i]) && key[i] != '_')
				break;
		if (key[i] == '\0') {
			snprintf(out, outlen, "%s.%s", path, key);
			return;
		}
	}
	len = strlen(path);
	snprintf(out, outlen, "%s[\"", path);
	for (i = 0; key[i] != '\0' && len + 3 < outlen; i++) {
		if (key[i] == '"' || key[i] == '\\')
			out[len++] = '\\';
		out[len++] = key[i];
	}
	out[len] = '\0';
	snprintf(out + len, outlen - len, "\"]");
}

static void
path_index(char *out, size_t outlen, const char *path, size_t index)
{
	snprintf(out, outlen, "%s[%zu]", path, index);
}

static int
is_number(const struct djv *v)
{
	return (v->type == DJV_INT || v->type == DJV_UINT || v->type == DJV_REAL);
}

static int
numbers_equal(const struct djv *a, const struct djv *b)
{
	if (a->type == DJV_REAL || b->type == DJV_REAL) {
		double da = a->type == DJV_REAL ? a->u.d :
		    (a->type == DJV_INT ? (double)a->u.i : (double)a->u.u);
		double db = b->type == DJV_REAL ? b->u.d :
		    (b->type == DJV_INT ? (double)b->u.i : (double)b->u.u);

		return (da == db);
	}
	if (a->type == DJV_INT && b->type == DJV_INT)
		return (a->u.i == b->u.i);
	if (a->type == DJV_UINT && b->type == DJV_UINT)
		return (a->u.u == b->u.u);
	if (a->type == DJV_INT)
		return (a->u.i >= 0 && (uint64_t)a->u.i == b->u.u);
	return (b->u.i >= 0 && (uint64_t)b->u.i == a->u.u);
}

static void diff_value(const struct djv *a, const struct djv *b,
    const char *path, FILE *out, size_t *count);

static void
report_pair(const struct djv *a, const struct djv *b, const char *path,
    FILE *out, size_t *count)
{
	fprintf(out, "diff %s: ", path);
	djv_write(a, out, 0);
	fputs(" != ", out);
	djv_write(b, out, 0);
	fputc('\n', out);
	(*count)++;
}

static int
scalars_equal(const struct djv *a, const struct djv *b)
{
	switch (a->type) {
	case DJV_BOOL:
		return (a->u.b == b->u.b);
	case DJV_INT:
	case DJV_UINT:
	case DJV_REAL:
		return (numbers_equal(a, b));
	case DJV_STR:
		return (strcmp(a->u.s, b->u.s) == 0);
	default:
		return (1);
	}
}

static const struct djv *
find_member(const struct djv *obj, const char *key)
{
	size_t j;

	for (j = 0; j < obj->u.obj.n; j++)
		if (strcmp(key, obj->u.obj.k[j]) == 0)
			return (obj->u.obj.v[j]);
	return (NULL);
}

static void
diff_array(const struct djv *a, const struct djv *b, const char *path,
    FILE *out, size_t *count)
{
	char sub[512];
	size_t i;

	if (a->u.arr.n != b->u.arr.n) {
		fprintf(out, "diff %s.length: %zu != %zu\n", path,
		    a->u.arr.n, b->u.arr.n);
		(*count)++;
	}
	for (i = 0; i < a->u.arr.n && i < b->u.arr.n; i++) {
		path_index(sub, sizeof(sub), path, i);
		diff_value(a->u.arr.v[i], b->u.arr.v[i], sub, out, count);
	}
}

/* The keys of FROM that TO lacks, reported with WHAT. */
static void
diff_missing_keys(const struct djv *from, const struct djv *to,
    const char *path, const char *what, FILE *out, size_t *count)
{
	char sub[512];
	size_t i;

	for (i = 0; i < from->u.obj.n; i++) {
		if (find_member(to, from->u.obj.k[i]) != NULL)
			continue;
		path_key(sub, sizeof(sub), path, from->u.obj.k[i]);
		fprintf(out, "diff %s: %s\n", sub, what);
		(*count)++;
	}
}

static void
diff_object(const struct djv *a, const struct djv *b, const char *path,
    FILE *out, size_t *count)
{
	char sub[512];
	const struct djv *other;
	size_t i;

	diff_missing_keys(a, b, path, "missing in B", out, count);
	diff_missing_keys(b, a, path, "only in B", out, count);
	for (i = 0; i < a->u.obj.n; i++) {
		other = find_member(b, a->u.obj.k[i]);
		if (other == NULL)
			continue;
		path_key(sub, sizeof(sub), path, a->u.obj.k[i]);
		diff_value(a->u.obj.v[i], other, sub, out, count);
	}
}

static void
diff_value(const struct djv *a, const struct djv *b, const char *path,
    FILE *out, size_t *count)
{
	if (a->type != b->type && !(is_number(a) && is_number(b))) {
		report_pair(a, b, path, out, count);
		return;
	}
	if (a->type == DJV_ARR)
		diff_array(a, b, path, out, count);
	else if (a->type == DJV_OBJ)
		diff_object(a, b, path, out, count);
	else if (!scalars_equal(a, b)) {
		if (a->type == DJV_BOOL) {
			fprintf(out, "diff %s: %d != %d\n", path, a->u.b, b->u.b);
			(*count)++;
		} else
			report_pair(a, b, path, out, count);
	}
}

size_t
djv_diff(const struct djv *a, const struct djv *b, const char *path, FILE *out)
{
	size_t count = 0;

	diff_value(a, b, path, out, &count);
	return (count);
}
