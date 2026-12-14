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
#define KEY_EVIDENCE "evidence"
#define ASCII_LIMIT 0x80
#define HEX_DIGITS 4
#define HEX_BASE 16
#define DECIMAL_BASE 10
#define SPACE_CHAR 0x20
#define NONASCII_PLACEHOLDER '?'
#define LITERAL_FALSE "false"
#define LITERAL_TRUE "true"

/* A fix object read so far: all three members are required. */
struct fix_object {
	char name[FIX_TEXT_MAX];
	int have_name;
	int needed;
	int have_needed;
	int have_evidence;
};

static const char *
skip_space(const char *p)
{
	while (*p != '\0' && isspace((unsigned char)*p))
		p++;
	return (p);
}

/*
 * The value of the four hexadecimal digits at p, or -1 when they are not four
 * hexadecimal digits (the string ends first, or a character is not a digit).
 * Time: O(1).  Space: O(1).
 */
static int
hex4(const char *p)
{
	int value = 0, i;

	for (i = 0; i < HEX_DIGITS; i++) {
		if (!isxdigit((unsigned char)p[i]))
			return (-1);
		value = value * HEX_BASE + (isdigit((unsigned char)p[i]) ?
		    p[i] - '0' : tolower((unsigned char)p[i]) - 'a' + DECIMAL_BASE);
	}
	return (value);
}

/*
 * Decode the escape that starts at p (the backslash) into *out and its length
 * into *used.  JSON's own escapes only: \" \\ \/ \b \f \n \r \t and \uXXXX
 * (an ASCII character as itself, any other as a placeholder, because the
 * names compared are ASCII).  Returns 0 for anything else.
 * Time: O(1).  Space: O(1).
 */
static int
decode_escape(const char *p, char *out, size_t *used)
{
	int value;

	*used = 2;
	switch (p[1]) {
	case '"': case '\\': case '/': *out = p[1]; return (1);
	case 'n': *out = '\n'; return (1);
	case 't': *out = '\t'; return (1);
	case 'r': *out = '\r'; return (1);
	case 'b': *out = '\b'; return (1);
	case 'f': *out = '\f'; return (1);
	case 'u':
		value = hex4(p + 2);
		if (value < 0)
			return (0);
		*used = 2 + HEX_DIGITS;
		*out = (value > 0 && value < ASCII_LIMIT) ? (char)value : NONASCII_PLACEHOLDER;
		return (1);
	default:
		return (0);
	}
}

/*
 * Read the string that starts at the quote p into out (cut to size - 1; the
 * escapes of JSON are decoded).  Returns the text after the closing quote, or
 * NULL when the string does not end, has a raw control character or has an
 * escape JSON does not define.
 * Time: O(length).  Space: O(1).
 */
static const char *
read_string(const char *p, char *out, size_t size)
{
	size_t used = 0, step;
	char c;

	for (p++; *p != '\0' && *p != '"'; p += step) {
		step = 1;
		c = *p;
		if ((unsigned char)c < SPACE_CHAR)
			return (NULL);
		if (c == '\\' && !decode_escape(p, &c, &step))
			return (NULL);
		if (out != NULL && used + 1 < size)
			out[used++] = c;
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
			} else if (strcmp(key, KEY_EVIDENCE) == 0) {
				fix->have_evidence = 1;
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
	return (fix->have_name && fix->have_needed && fix->have_evidence ? p + 1 : NULL);
}

/*
 * 1 unless the text records the fix as not needed.  The whole list is read
 * before an answer is given: every object needs its name, its needed flag and
 * its evidence, the objects are separated by commas, the list ends with its
 * bracket, and the fix is named once.  Anything else (no list, a malformed or
 * truncated list, a duplicate, no object for the fix) answers 1: applying a
 * fix that is not needed does no harm, and leaving one out does.
 * Time: O(length).  Space: O(1).
 */
static int
fix_needed_in(const char *text, const char *name)
{
	struct fix_object fix;
	const char *p = find_fixes_array(text);
	int found = 0, answer = 1;

	if (p == NULL)
		return (1);
	p = skip_space(p);
	while (*p == '{') {
		p = read_fix_object(p, &fix);
		if (p == NULL)
			return (1);
		if (strcmp(fix.name, name) == 0) {
			if (found)
				return (1);
			found = 1;
			answer = fix.needed;
		}
		p = skip_space(p);
		if (*p == ',') {
			p = skip_space(p + 1);
			if (*p != '{')
				return (1);
		} else if (*p != ']') {
			return (1);
		}
	}
	if (*p != ']')
		return (1);
	return (found ? answer : 1);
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
	text = malloc(VERSION_JSON_MAX + 2);
	if (text != NULL) {
		used = fread(text, 1, VERSION_JSON_MAX + 1, fp);
		text[used] = '\0';
		/* A file larger than the cap is cut: the answer would depend on where. */
		if (used <= VERSION_JSON_MAX)
			needed = fix_needed_in(text, name);
		free(text);
	}
	fclose(fp);
	return (needed);
}
