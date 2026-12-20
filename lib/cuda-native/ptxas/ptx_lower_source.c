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

/* A ret terminates the thread only in a kernel. Ignore braces in strings
 * and comments, and remember a pending entry across its parameter list. */
struct scope {
	size_t depth;
	bool entry;
};

static void
track_scope(struct scope *scope, const char *p, const char *end)
{
	static const char entry[] = ".entry";
	size_t n = sizeof(entry) - 1;

	if (*p == '{')
		scope->depth++;
	else if (*p == '}' && scope->depth) {
		if (--scope->depth == 0)
			scope->entry = false;
	} else if (!scope->depth && *p == ';')
		scope->entry = false;
	else if (!scope->depth && (size_t)(end - p) > n &&
	    !memcmp(p, entry, n) && isspace((unsigned char)p[n]))
		scope->entry = true;
}

/* Serial launches satisfy both grid dependencies (cuda_launch_ex.c).
 * Only consume a complete, operand-free statement. PTX comments between
 * tokens count as whitespace, including before the terminator. */
static const char *
grid_control(const char *p, const char *end)
{
	static const char *const ops[] = {
		"griddepcontrol.wait", "griddepcontrol.launch_dependents"
	};
	size_t i, length;

	for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
		length = strlen(ops[i]);
		if ((size_t)(end - p) <= length || memcmp(p, ops[i], length))
			continue;
		p += length;
		while (p < end) {
			if (isspace((unsigned char)*p))
				p++;
			else if (*p == '/' && p + 1 < end &&
			    (p[1] == '/' || p[1] == '*'))
				p = skip(p, end);
			else
				return (*p == ';' ? p + 1 : NULL);
		}
		return (NULL);
	}
	return (NULL);
}

static const char *
instruction(FILE *out, const char *p, const char *end, struct scope scope)
{
	static const char exit_op[] = "exit";
	size_t n = sizeof(exit_op) - 1;

	if (*p == 'g')
		return (scope.depth ? grid_control(p, end) : NULL);
	if (scope.entry && scope.depth && (size_t)(end - p) > n &&
	    !memcmp(p, exit_op, n)) {
		p += n;
		while (p < end && isspace((unsigned char)*p))
			p++;
		if (p == end || *p != ';')
			return (NULL);
		fputs("ret;", out);
		return (p + 1);
	}
	return (ptx_expand(out, p, end));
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
	struct scope scope = {0};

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
		track_scope(&scope, p, end);
		if (boundary && isalpha((unsigned char)*p)) {
			fwrite(start, 1, p - start, out);
			start = p;
			next = instruction(out, p, end, scope);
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
