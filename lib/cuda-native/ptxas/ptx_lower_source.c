/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Expand scalar PTX into the integer subset of the native helper. Keep
 * original PTX in the cubin and leave diagnostics to the helper.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ptx_lower.h"

/* Advance over a quoted string or comment without matching its contents. */
static const char *
skip(const char *p, const char *end)
{
	if (*p == '"') {
		while (++p < end) {
			if (*p == '"')
				return (p + 1);
			if (*p == '\\' && p + 1 < end)
				p++;
		}
	} else if (p + 1 < end && p[1] == '/') {
		while (p < end && *p != '\n')
			p++;
	} else if (p + 1 < end && p[1] == '*') {
		p += 2;
		while (end - p >= 2 && !(p[0] == '*' && p[1] == '/'))
			p++;
		return (end - p >= 2 ? p + 2 : end);
	} else
		p++;
	return (p);
}

static bool
source_directive(const char *p, const char *end)
{
	static const char *const names[] = { ".file", ".loc" };
	size_t i, length;

	if (*p != '.')
		return (false);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		length = strlen(names[i]);
		if ((size_t)(end - p) > length && !memcmp(p, names[i], length) &&
		    isspace((unsigned char)p[length]))
			return (true);
	}
	return (false);
}

static bool
statement_boundary(char ch)
{
	return (ch == '{' || ch == '}' || ch == ';' || ch == ':');
}

char *
ptx_lower(const char *text, size_t len, size_t *size)
{
	const char *p = text, *end = text + len, *start = text, *next;
	char *data = NULL;
	FILE *out = open_memstream(&data, size);
	bool boundary = false, failed;

	if (out == NULL)
		return (NULL);
	while (p < end) {
		if (*p == '/' || *p == '"') {
			if (*p == '"')
				boundary = false;
			p = skip(p, end);
			continue;
		}
		if (boundary && source_directive(p, end)) {
			/* Source directives end at the newline, without a semicolon. */
			while (p < end && *p != '\n')
				p++;
			continue;
		}
		if (boundary && isalpha((unsigned char)*p)) {
			fwrite(start, 1, p - start, out);
			start = p;
			next = ptx_expand(out, p, end);
			if (next != NULL) {
				while (p < next)
					if (*p++ == '\n')
						fputc('\n', out);
				start = next;
				continue;
			}
		}
		if (!isspace((unsigned char)*p))
			boundary = statement_boundary(*p);
		p++;
	}
	fwrite(start, 1, end - start, out);
	failed = ferror(out);
	if (fclose(out) != 0 || failed) {
		free(data);
		return (NULL);
	}
	return (data);
}
