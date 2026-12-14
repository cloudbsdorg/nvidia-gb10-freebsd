/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_json.c - construct and write the JSON value tree of drm-golden(8)
 * (Track #2381).
 */

#include "dg_json.h"

#include <stdlib.h>
#include <string.h>

static struct djv *
djv_alloc(enum djv_type type)
{
	struct djv *value;

	value = calloc(1, sizeof(*value));
	if (value != NULL)
		value->type = type;
	return (value);
}

struct djv *
djv_null(void)
{
	return (djv_alloc(DJV_NULL));
}

struct djv *
djv_bool(int value)
{
	struct djv *v = djv_alloc(DJV_BOOL);

	if (v != NULL)
		v->u.b = value != 0;
	return (v);
}

struct djv *
djv_int(int64_t value)
{
	struct djv *v = djv_alloc(DJV_INT);

	if (v != NULL)
		v->u.i = value;
	return (v);
}

struct djv *
djv_uint(uint64_t value)
{
	struct djv *v = djv_alloc(DJV_UINT);

	if (v != NULL)
		v->u.u = value;
	return (v);
}

struct djv *
djv_real(double value)
{
	struct djv *v = djv_alloc(DJV_REAL);

	if (v != NULL)
		v->u.d = value;
	return (v);
}

struct djv *
djv_str(const char *value)
{
	struct djv *v = djv_alloc(DJV_STR);

	if (v == NULL)
		return (NULL);
	v->u.s = strdup(value != NULL ? value : "");
	if (v->u.s == NULL) {
		free(v);
		return (NULL);
	}
	return (v);
}

struct djv *
djv_arr(void)
{
	return (djv_alloc(DJV_ARR));
}

struct djv *
djv_obj(void)
{
	return (djv_alloc(DJV_OBJ));
}

void
djv_free(struct djv *value)
{
	size_t i;

	if (value == NULL)
		return;
	switch (value->type) {
	case DJV_STR:
		free(value->u.s);
		break;
	case DJV_ARR:
		for (i = 0; i < value->u.arr.n; i++)
			djv_free(value->u.arr.v[i]);
		free(value->u.arr.v);
		break;
	case DJV_OBJ:
		for (i = 0; i < value->u.obj.n; i++) {
			free(value->u.obj.k[i]);
			djv_free(value->u.obj.v[i]);
		}
		free(value->u.obj.k);
		free(value->u.obj.v);
		break;
	default:
		break;
	}
	free(value);
}

struct djv *
djv_push(struct djv *array, struct djv *child)
{
	struct djv **grown;

	if (array == NULL || array->type != DJV_ARR || child == NULL)
		return (NULL);
	if (array->u.arr.n == array->u.arr.cap) {
		size_t cap = array->u.arr.cap == 0 ? 8 : array->u.arr.cap * 2;

		grown = realloc(array->u.arr.v, cap * sizeof(*grown));
		if (grown == NULL)
			return (NULL);
		array->u.arr.v = grown;
		array->u.arr.cap = cap;
	}
	array->u.arr.v[array->u.arr.n++] = child;
	return (child);
}

static long
obj_index(const struct djv *object, const char *key)
{
	size_t i;

	for (i = 0; i < object->u.obj.n; i++)
		if (strcmp(object->u.obj.k[i], key) == 0)
			return ((long)i);
	return (-1);
}

struct djv *
djv_put(struct djv *object, const char *key, struct djv *child)
{
	struct djv **grownv;
	char **grownk;
	long at;

	if (object == NULL || object->type != DJV_OBJ || child == NULL) {
		djv_free(child);
		return (NULL);
	}
	at = obj_index(object, key);
	if (at >= 0) {
		djv_free(object->u.obj.v[at]);
		object->u.obj.v[at] = child;
		return (child);
	}
	if (object->u.obj.n == object->u.obj.cap) {
		size_t cap = object->u.obj.cap == 0 ? 8 : object->u.obj.cap * 2;

		grownk = realloc(object->u.obj.k, cap * sizeof(*grownk));
		if (grownk == NULL) {
			djv_free(child);
			return (NULL);
		}
		object->u.obj.k = grownk;
		grownv = realloc(object->u.obj.v, cap * sizeof(*grownv));
		if (grownv == NULL) {
			djv_free(child);
			return (NULL);
		}
		object->u.obj.v = grownv;
		object->u.obj.cap = cap;
	}
	object->u.obj.k[object->u.obj.n] = strdup(key);
	if (object->u.obj.k[object->u.obj.n] == NULL) {
		djv_free(child);
		return (NULL);
	}
	object->u.obj.v[object->u.obj.n] = child;
	object->u.obj.n++;
	return (child);
}

struct djv *djv_put_str(struct djv *o, const char *k, const char *v)
{ return (djv_put(o, k, djv_str(v))); }
struct djv *djv_put_int(struct djv *o, const char *k, int64_t v)
{ return (djv_put(o, k, djv_int(v))); }
struct djv *djv_put_uint(struct djv *o, const char *k, uint64_t v)
{ return (djv_put(o, k, djv_uint(v))); }
struct djv *djv_put_bool(struct djv *o, const char *k, int v)
{ return (djv_put(o, k, djv_bool(v))); }
struct djv *djv_put_null(struct djv *o, const char *k)
{ return (djv_put(o, k, djv_null())); }
struct djv *djv_put_arr(struct djv *o, const char *k)
{ return (djv_put(o, k, djv_arr())); }
struct djv *djv_put_obj(struct djv *o, const char *k)
{ return (djv_put(o, k, djv_obj())); }

struct djv *
djv_get(const struct djv *object, const char *key)
{
	long at;

	if (object == NULL || object->type != DJV_OBJ)
		return (NULL);
	at = obj_index(object, key);
	return (at >= 0 ? object->u.obj.v[at] : NULL);
}

const char *
djv_get_str(const struct djv *object, const char *key)
{
	struct djv *v = djv_get(object, key);

	return (v != NULL && v->type == DJV_STR ? v->u.s : NULL);
}

uint64_t
djv_get_uint(const struct djv *object, const char *key)
{
	struct djv *v = djv_get(object, key);

	if (v == NULL)
		return (0);
	if (v->type == DJV_UINT)
		return (v->u.u);
	if (v->type == DJV_INT && v->u.i >= 0)
		return ((uint64_t)v->u.i);
	return (0);
}

static void
write_string(const char *s, FILE *out)
{
	unsigned char c;

	fputc('"', out);
	for (; *s != '\0'; s++) {
		c = (unsigned char)*s;
		switch (c) {
		case '"': fputs("\\\"", out); break;
		case '\\': fputs("\\\\", out); break;
		case '\b': fputs("\\b", out); break;
		case '\f': fputs("\\f", out); break;
		case '\n': fputs("\\n", out); break;
		case '\r': fputs("\\r", out); break;
		case '\t': fputs("\\t", out); break;
		default:
			if (c < 0x20)
				fprintf(out, "\\u%04x", c);
			else
				fputc(c, out);
		}
	}
	fputc('"', out);
}

static void
write_indent(FILE *out, int depth)
{
	int i;

	for (i = 0; i < depth; i++)
		fputs("  ", out);
}

static void write_value(const struct djv *v, FILE *out, int pretty, int depth);

static void
write_scalar(const struct djv *v, FILE *out)
{
	switch (v->type) {
	case DJV_BOOL:
		fputs(v->u.b ? "true" : "false", out);
		break;
	case DJV_INT:
		fprintf(out, "%lld", (long long)v->u.i);
		break;
	case DJV_UINT:
		fprintf(out, "%llu", (unsigned long long)v->u.u);
		break;
	case DJV_REAL:
		fprintf(out, "%.17g", v->u.d);
		break;
	case DJV_STR:
		write_string(v->u.s, out);
		break;
	default:
		fputs("null", out);
		break;
	}
}

/* The break before member I of a container: the comma, the newline, the indent. */
static void
write_member_break(FILE *out, int pretty, int depth, size_t i)
{
	if (i > 0)
		fputc(',', out);
	if (pretty) {
		fputc('\n', out);
		write_indent(out, depth + 1);
	}
}

static void
write_container_end(FILE *out, int pretty, int depth, char close)
{
	if (pretty) {
		fputc('\n', out);
		write_indent(out, depth);
	}
	fputc(close, out);
}

/* An array or an object: its members, one per line when pretty. */
static void
write_container(const struct djv *v, FILE *out, int pretty, int depth)
{
	int is_obj = v->type == DJV_OBJ;
	size_t n = is_obj ? v->u.obj.n : v->u.arr.n;
	size_t i;

	if (n == 0) {
		fputs(is_obj ? "{}" : "[]", out);
		return;
	}
	fputc(is_obj ? '{' : '[', out);
	for (i = 0; i < n; i++) {
		write_member_break(out, pretty, depth, i);
		if (is_obj) {
			write_string(v->u.obj.k[i], out);
			fputc(':', out);
			if (pretty)
				fputc(' ', out);
		}
		write_value(is_obj ? v->u.obj.v[i] : v->u.arr.v[i], out,
		    pretty, depth + 1);
	}
	write_container_end(out, pretty, depth, is_obj ? '}' : ']');
}

static void
write_value(const struct djv *v, FILE *out, int pretty, int depth)
{
	if (v->type == DJV_ARR || v->type == DJV_OBJ)
		write_container(v, out, pretty, depth);
	else
		write_scalar(v, out);
}

void
djv_write(const struct djv *value, FILE *out, int pretty)
{
	if (value == NULL) {
		fputs("null", out);
		return;
	}
	write_value(value, out, pretty, 0);
	if (pretty)
		fputc('\n', out);
}
