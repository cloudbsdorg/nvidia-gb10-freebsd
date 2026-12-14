/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_json.h - the JSON value tree drm-golden(8) records, merges, compares and
 * writes (Track #2381).
 *
 * One tree type is used for all four jobs so a fixture is never re-shaped
 * between them: record builds a tree, the identity merge moves child trees
 * into it, the writer prints it, and compare walks two trees.  Values are
 * malloc'd; djv_free() releases a whole tree.
 */

#ifndef DG_JSON_H
#define DG_JSON_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum djv_type {
	DJV_NULL,
	DJV_BOOL,
	DJV_INT,
	DJV_UINT,
	DJV_REAL,
	DJV_STR,
	DJV_ARR,
	DJV_OBJ
};

struct djv {
	enum djv_type	type;
	union {
		int		b;
		int64_t		i;
		uint64_t	u;
		double		d;
		char		*s;
		struct {
			struct djv	**v;
			size_t		n;
			size_t		cap;
		} arr;
		struct {
			char		**k;
			struct djv	**v;
			size_t		n;
			size_t		cap;
		} obj;
	} u;
};

struct djv *djv_null(void);
struct djv *djv_bool(int value);
struct djv *djv_int(int64_t value);
struct djv *djv_uint(uint64_t value);
struct djv *djv_real(double value);
struct djv *djv_str(const char *value);
struct djv *djv_arr(void);
struct djv *djv_obj(void);
void djv_free(struct djv *value);

/* Append to an array; returns the child (owned by the array). */
struct djv *djv_push(struct djv *array, struct djv *child);

/* Put a key in an object; returns the child (owned by the object).  A repeated
 * key replaces the earlier value and frees it. */
struct djv *djv_put(struct djv *object, const char *key, struct djv *child);
struct djv *djv_put_str(struct djv *object, const char *key, const char *value);
struct djv *djv_put_int(struct djv *object, const char *key, int64_t value);
struct djv *djv_put_uint(struct djv *object, const char *key, uint64_t value);
struct djv *djv_put_bool(struct djv *object, const char *key, int value);
struct djv *djv_put_null(struct djv *object, const char *key);
struct djv *djv_put_arr(struct djv *object, const char *key);
struct djv *djv_put_obj(struct djv *object, const char *key);

/* Lookups; NULL when absent or the wrong shape. */
struct djv *djv_get(const struct djv *object, const char *key);
const char *djv_get_str(const struct djv *object, const char *key);
uint64_t djv_get_uint(const struct djv *object, const char *key);

/* Serialise: pretty (indent 2) for --json, one compact line for --jsonl. */
void djv_write(const struct djv *value, FILE *out, int pretty);

/* The most bytes a fixture may have: a bound on what a parse allocates. */
#define DJV_INPUT_LIMIT		(64u << 20)

/* Parse a sequence of JSON values from a file.  Returns the number of values
 * parsed (0 with *err set when the file holds none, -1 on a syntax error) and
 * stores them in *values (malloc'd, caller frees with djv_free_list()). */
long djv_parse_file(FILE *in, struct djv ***values, char *err, size_t errlen);
void djv_free_list(struct djv **values, size_t n);

/* Compare two trees, reporting each difference under the given JSON path
 * prefix (for example "$" or "$[2]").  Returns the number of differences. */
size_t djv_diff(const struct djv *a, const struct djv *b, const char *path,
    FILE *out);

#endif /* DG_JSON_H */
