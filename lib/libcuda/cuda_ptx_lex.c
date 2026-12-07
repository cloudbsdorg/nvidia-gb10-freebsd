/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The tokens of the PTX scan: the comments, the strings, the words and the
 * punctuation of a module.  A token is a pointer into the text of the
 * module; the scan never copies the text it reads.
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_ptx_internal.h"

/* The two characters of a comment delimiter: slash-slash, slash-star,
 * star-slash. */
#define CUDA_PTX_COMMENT_DELIM_LEN 2

int
cuda_ptx_fail(cuda_ptx_scan_state *sc, unsigned line, const char *fmt, ...)
{
	/* One formatted message; the line is kept beside it. */
	__builtin_va_list ap;

	if (sc->info->error[0] == '\0') {
		__builtin_va_start(ap, fmt);
		vsnprintf(sc->info->error, sizeof(sc->info->error), fmt, ap);
		__builtin_va_end(ap);
		sc->info->line = line;
	}
	return (-1);
}

static int
word_char(int c)
{
	return (isalnum((unsigned char)c) || c == '_' || c == '$' || c == '.' ||
	    c == '%' || c == '@');
}

static void
skip_space(cuda_ptx_scan_state *sc)
{
	while (sc->p < sc->end && isspace((unsigned char)*sc->p)) {
		if (*sc->p == '\n')
			sc->line++;
		sc->p++;
	}
}

/* Skip one comment if one starts here: 1 skipped, 0 none, -1 not closed. */
static int
skip_comment(cuda_ptx_scan_state *sc)
{
	unsigned start = sc->line;

	if (sc->end - sc->p < CUDA_PTX_COMMENT_DELIM_LEN || sc->p[0] != '/')
		return (0);
	if (sc->p[1] == '/') {
		while (sc->p < sc->end && *sc->p != '\n')
			sc->p++;
		return (1);
	}
	if (sc->p[1] != '*')
		return (0);
	sc->p += CUDA_PTX_COMMENT_DELIM_LEN;
	while (sc->end - sc->p >= CUDA_PTX_COMMENT_DELIM_LEN &&
	    !(sc->p[0] == '*' && sc->p[1] == '/')) {
		if (*sc->p == '\n')
			sc->line++;
		sc->p++;
	}
	if (sc->end - sc->p < CUDA_PTX_COMMENT_DELIM_LEN)
		return (cuda_ptx_fail(sc, start, "a comment is not closed"));
	sc->p += CUDA_PTX_COMMENT_DELIM_LEN;
	return (1);
}

/* A string (pragma text) is one word. */
static int
read_string(cuda_ptx_scan_state *sc, cuda_ptx_token *t)
{
	t->s = sc->p++;
	while (sc->p < sc->end && *sc->p != '"' && *sc->p != '\n')
		sc->p++;
	if (sc->p >= sc->end || *sc->p != '"')
		return (cuda_ptx_fail(sc, t->line, "a string is not closed"));
	sc->p++;
	t->n = (size_t)(sc->p - t->s);
	t->punct = 0;
	return (0);
}

int
cuda_ptx_next_token(cuda_ptx_scan_state *sc, cuda_ptx_token *t)
{
	int skipped;

	do {
		skip_space(sc);
		skipped = skip_comment(sc);
		if (skipped < 0)
			return (-1);
	} while (skipped > 0);
	t->line = sc->line;
	t->s = sc->p;
	t->n = 0;
	if (sc->p >= sc->end) {
		t->punct = -1;
		return (0);
	}
	if (*sc->p == '"')
		return (read_string(sc, t));
	t->punct = 0;
	if (word_char((unsigned char)*sc->p)) {
		while (sc->p < sc->end && word_char((unsigned char)*sc->p))
			sc->p++;
		t->n = (size_t)(sc->p - t->s);
		return (0);
	}
	t->n = 1;
	t->punct = (unsigned char)*sc->p++;
	return (0);
}

int
cuda_ptx_is(const cuda_ptx_token *t, const char *text)
{
	return (t->punct == 0 && strlen(text) == t->n &&
	    memcmp(t->s, text, t->n) == 0);
}

int
cuda_ptx_is_any(const cuda_ptx_token *t, const char *const *names)
{
	for (; *names != NULL; names++)
		if (cuda_ptx_is(t, *names))
			return (1);
	return (0);
}

int
cuda_ptx_parse_uint(const cuda_ptx_token *t, unsigned long *value)
{
	char text[32];
	char *end;

	if (t->punct != 0 || t->n == 0 || t->n >= sizeof(text) ||
	    !isdigit((unsigned char)t->s[0]))
		return (-1);
	memcpy(text, t->s, t->n);
	text[t->n] = '\0';
	*value = strtoul(text, &end, 0);
	if (*end != '\0')
		return (-1);
	return (0);
}

int
cuda_ptx_copy_name(cuda_ptx_scan_state *sc, const cuda_ptx_token *t, char *name)
{
	if (t->punct != 0 || t->n == 0 || t->n >= CUDA_PTX_NAME_MAX ||
	    !(isalpha((unsigned char)t->s[0]) || t->s[0] == '_' ||
	    t->s[0] == '$'))
		return (cuda_ptx_fail(sc, t->line, "a name is expected here"));
	memcpy(name, t->s, t->n);
	name[t->n] = '\0';
	return (0);
}
