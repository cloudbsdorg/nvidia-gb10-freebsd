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
	bool retry_reserved;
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
exit_terminator(const char *p, const char *end)
{
	while (p < end) {
		if (isspace((unsigned char)*p))
			p++;
		else if (end - p >= 2 && *p == '/' && (p[1] == '/' || p[1] == '*'))
			p = skip(p, end);
		else
			return (*p == ';' ? p : NULL);
	}
	return (NULL);
}

static const char *
delimiter(const char *p, const char *end, char ch)
{
	if (!p)
		return (NULL);
	while (p < end && isspace((unsigned char)*p))
		p++;
	return (p < end && *p == ch ? p + 1 : NULL);
}

/* PTX ldu.global requires a warp-uniform address in read-only global
 * memory. An ordinary load reads the same value under that contract. */
static const char *
uniform_load(FILE *out, const char *p, const char *end)
{
	static const char *const types[] = {
		"u32", "b32", "s32", "f32", "u64", "b64", "s64", "f64"
	};
	char dst[REGISTER_SIZE], address[REGISTER_SIZE];

	for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		size_t n = strlen(types[i]);
		if ((size_t)(end - p) <= n || memcmp(p, types[i], n) ||
		    !isspace((unsigned char)p[n]))
			continue;
		p = ptx_register(p + n, end, dst, ',');
		p = delimiter(p, end, '[');
		p = ptx_register(p, end, address, ']');
		p = delimiter(p, end, ';');
		if (p)
			fprintf(out, "ld.global.%s %s,[%s];", types[i], dst, address);
		return (p);
	}
	return (NULL);
}

/* Start with an expected value of zero. A failed CAS returns the
 * observed value for the next iteration without a non-atomic load. */
static const char *
counter(FILE *out, const char *p, const char *end, bool decrement)
{
	char dst[REGISTER_SIZE], address[REGISTER_SIZE], limit[REGISTER_SIZE];
	size_t id = end - p;

	if (p == end || !isspace((unsigned char)*p))
		return (NULL);
	p = ptx_register(p, end, dst, ',');
	p = delimiter(p, end, '[');
	p = ptx_register(p, end, address, ']');
	p = delimiter(p, end, ',');
	p = ptx_register(p, end, limit, ';');
	if (!p)
		return (NULL);
	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y; .reg .b32 %%__cn_t;"
	    ".reg .pred %%__cn_r; mov.u32 %%__cn_x,0;"
	    "__cn_retry_%zu: mov.u32 %%__cn_y,%%__cn_x;", id);
	if (decrement)
		fprintf(out, "sub.u32 %%__cn_t,%%__cn_y,1;"
		    "setp.gt.u32 %%__cn_r,%%__cn_y,%s; @%%__cn_r mov.u32 %%__cn_t,%s;"
		    "setp.eq.u32 %%__cn_r,%%__cn_y,0; @%%__cn_r mov.u32 %%__cn_t,%s;",
		    limit, limit, limit);
	else
		fprintf(out, "add.u32 %%__cn_t,%%__cn_y,1;"
		    "setp.ge.u32 %%__cn_r,%%__cn_y,%s; @%%__cn_r mov.u32 %%__cn_t,0;", limit);
	fprintf(out, "atom.global.cas.b32 %%__cn_x,[%s],%%__cn_y,%%__cn_t;"
	    "setp.ne.u32 %%__cn_r,%%__cn_x,%%__cn_y; @%%__cn_r bra __cn_retry_%zu;"
	    "mov.u32 %s,%%__cn_y; }", address, id, dst);
	return (p);
}

static const char *
instruction(FILE *out, const char *p, const char *end, struct scope scope)
{
	static const char exit_op[] = "exit";
	size_t n = sizeof(exit_op) - 1;

	if (*p == 'g')
		return (scope.depth ? grid_control(p, end) : NULL);
#define PREFIX(name) ((size_t)(end - p) >= sizeof(name) - 1 && !memcmp(p, name, sizeof(name) - 1))
	if (PREFIX("ldu.global."))
		return (uniform_load(out, p + sizeof("ldu.global.") - 1, end));
	if (!scope.retry_reserved && PREFIX("atom.global.inc.u32"))
		return (counter(out, p + sizeof("atom.global.inc.u32") - 1, end, false));
	if (!scope.retry_reserved && PREFIX("atom.global.dec.u32"))
		return (counter(out, p + sizeof("atom.global.dec.u32") - 1, end, true));
#undef PREFIX
	if (scope.entry && scope.depth && (size_t)(end - p) > n &&
	    !memcmp(p, exit_op, n)) {
		p = exit_terminator(p + n, end);
		if (p == NULL)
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
	struct scope scope = {
		.retry_reserved = memmem(text, len, "__cn_retry_", sizeof("__cn_retry_") - 1) != NULL
	};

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
