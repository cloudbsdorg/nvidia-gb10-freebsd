/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_fixes.c - which fixes the SDK applies for its clang (Track #2804).
 * mksdk.sh probes each fix and records the answer in the "fixes" list of
 * version.json; nvcc reads that list.  The reader walks the text as JSON
 * (strings with escapes, white space and the order of the members do not
 * matter) up to the list and through its objects; it does not search the
 * file for a serialized form.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvcc.h"

/* The most of version.json that is read: the record of a tree is far smaller. */
#define VERSION_JSON_MAX 65536
/* The longest member name or name value that is kept. */
#define FIX_TEXT_MAX 64
#define FIXES_KEY "fixes"
#define KEY_NAME "name"
#define KEY_NEEDED "needed"
#define LITERAL_FALSE "false"
#define LITERAL_TRUE "true"

/* A fix object read so far. */
struct fix_object {
	char name[FIX_TEXT_MAX];
	int have_name;
	int needed;
	int have_needed;
};

static const char *
skip_space(const char *p)
{
	while (*p != '\0' && isspace((unsigned char)*p))
		p++;
	return (p);
}

/*
 * Read the string that starts at the quote p into out (cut to size - 1, an
 * escaped character kept as the character after the backslash).  Returns the
 * text after the closing quote, or NULL when the string does not end.
 * Time: O(length).  Space: O(1).
 */
static const char *
read_string(const char *p, char *out, size_t size)
{
	size_t used = 0;

	for (p++; *p != '\0' && *p != '"'; p++) {
		if (*p == '\\' && p[1] != '\0')
			p++;
		if (out != NULL && used + 1 < size)
			out[used++] = *p;
	}
	if (out != NULL)
		out[used] = '\0';
	return (*p == '"' ? p + 1 : NULL);
}

/*
 * Find the array of the key "fixes": a string that is followed by a colon and
 * that names the key, then the bracket.  Returns the text after the bracket,
 * or NULL.
 * Time: O(length).  Space: O(1).
 */
static const char *
find_fixes_array(const char *p)
{
	char key[FIX_TEXT_MAX];

	while (*p != '\0') {
		if (*p != '"') {
			p++;
			continue;
		}
		p = read_string(p, key, sizeof(key));
		if (p == NULL)
			return (NULL);
		p = skip_space(p);
		if (*p == ':' && strcmp(key, FIXES_KEY) == 0) {
			p = skip_space(p + 1);
			return (*p == '[' ? p + 1 : NULL);
		}
	}
	return (NULL);
}

/*
 * Read the members of the object at the brace p into fix.  Returns the text
 * after the closing brace, or NULL when the object is not a flat object of
 * strings and booleans.
 * Time: O(length).  Space: O(1).
 */
static const char *
read_fix_object(const char *p, struct fix_object *fix)
{
	char key[FIX_TEXT_MAX], text[FIX_TEXT_MAX];

	memset(fix, 0, sizeof(*fix));
	p = skip_space(p + 1);
	while (*p != '}') {
		if (*p != '"')
			return (NULL);
		p = read_string(p, key, sizeof(key));
		if (p == NULL)
			return (NULL);
		p = skip_space(p);
		if (*p != ':')
			return (NULL);
		p = skip_space(p + 1);
		if (*p == '"') {
			p = read_string(p, text, sizeof(text));
			if (p == NULL)
				return (NULL);
			if (strcmp(key, KEY_NAME) == 0) {
				memcpy(fix->name, text, sizeof(fix->name));
				fix->have_name = 1;
			}
		} else if (strncmp(p, LITERAL_TRUE, strlen(LITERAL_TRUE)) == 0 ||
		    strncmp(p, LITERAL_FALSE, strlen(LITERAL_FALSE)) == 0) {
			if (strcmp(key, KEY_NEEDED) == 0) {
				fix->needed = (*p == 't');
				fix->have_needed = 1;
			}
			p += (*p == 't') ? strlen(LITERAL_TRUE) : strlen(LITERAL_FALSE);
		} else {
			return (NULL);
		}
		p = skip_space(p);
		if (*p == ',') {
			p = skip_space(p + 1);
			if (*p != '"')
				return (NULL);	/* a member must follow a comma */
		} else if (*p != '}') {
			return (NULL);
		}
	}
	return (p + 1);
}

/*
 * 1 unless the text records the fix as not needed.  Anything the reader does
 * not understand (no list, a malformed object) answers 1: applying a fix
 * that is not needed does no harm, and leaving one out does.
 * Time: O(length).  Space: O(1).
 */
static int
fix_needed_in(const char *text, const char *name)
{
	struct fix_object fix;
	const char *p = find_fixes_array(text);

	if (p == NULL)
		return (1);
	for (p = skip_space(p); *p == '{'; p = skip_space(p)) {
		p = read_fix_object(p, &fix);
		if (p == NULL)
			return (1);
		if (fix.have_name && fix.have_needed && strcmp(fix.name, name) == 0)
			return (fix.needed);
		p = skip_space(p);
		if (*p == ',')
			p = skip_space(p + 1);
	}
	return (1);
}

int
nvcc_sdk_fix_needed(const struct nvcc_env *env, const char *name)
{
	char path[4200], *text;
	size_t used;
	FILE *fp;
	int needed = 1;

	if (snprintf(path, sizeof(path), "%s/version.json", env->sdk) >= (int)sizeof(path))
		return (1);
	fp = fopen(path, "r");
	if (fp == NULL)
		return (1);
	text = malloc(VERSION_JSON_MAX + 1);
	if (text != NULL) {
		used = fread(text, 1, VERSION_JSON_MAX, fp);
		text[used] = '\0';
		needed = fix_needed_in(text, name);
		free(text);
	}
	fclose(fp);
	return (needed);
}
