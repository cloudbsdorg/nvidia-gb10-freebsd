/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_util.c - small helpers of nvcc: the refusal message, memory, and the
 * list of strings a command line is built in.
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "nvcc.h"

/* The first capacity of a list, in words. */
#define STRV_FIRST_CAP 16

/* Say what is wrong and stop with the refusal status.  Time: O(1). */
void
nvcc_fail(const char *fmt, ...)
{
	va_list ap;

	fflush(stdout);
	fprintf(stderr, "%s: ", NVCC_TOOL);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(NVCC_EXIT_REFUSED);
}

/* Time: O(size).  Space: O(size). */
void *
nvcc_alloc(size_t size)
{
	void *p = calloc(1, size != 0 ? size : 1);

	if (p == NULL) {
		fprintf(stderr, "%s: out of memory\n", NVCC_TOOL);
		exit(NVCC_EXIT_FAILED);
	}
	return (p);
}

/* Time: O(length).  Space: O(length). */
char *
nvcc_strdup(const char *s)
{
	char *d = nvcc_alloc(strlen(s) + 1);

	memcpy(d, s, strlen(s) + 1);
	return (d);
}

/* Time: O(1) amortized.  Space: O(1) amortized. */
void
nvcc_strv_add(struct nvcc_strv *sv, const char *s)
{
	if (sv->n + 2 > sv->cap) {
		size_t cap = sv->cap == 0 ? STRV_FIRST_CAP : sv->cap * 2;
		char **v = realloc(sv->v, cap * sizeof(*v));

		if (v == NULL) {
			fprintf(stderr, "%s: out of memory\n", NVCC_TOOL);
			exit(NVCC_EXIT_FAILED);
		}
		sv->v = v;
		sv->cap = cap;
	}
	sv->v[sv->n++] = nvcc_strdup(s);
	sv->v[sv->n] = NULL;
}

/* Time: O(words).  Space: O(words). */
void
nvcc_strv_add_all(struct nvcc_strv *to, const struct nvcc_strv *from)
{
	size_t i;

	for (i = 0; i < from->n; i++)
		nvcc_strv_add(to, from->v[i]);
}

/*
 * Add the words of a template: it is split at blanks, and each %s in a word
 * is the value.
 * Time: O(template + value).  Space: O(template + value).
 */
void
nvcc_strv_add_template(struct nvcc_strv *sv, const char *tmpl, const char *value)
{
	char *copy = nvcc_strdup(tmpl);
	char *save = NULL, *word;
	size_t room = strlen(tmpl) + (value != NULL ? strlen(value) : 0) + 1;
	char *built = nvcc_alloc(room);

	for (word = strtok_r(copy, " ", &save); word != NULL;
	    word = strtok_r(NULL, " ", &save)) {
		char *pct = strstr(word, "%s");

		if (pct != NULL && value != NULL) {
			snprintf(built, room, "%.*s%s%s", (int)(pct - word), word,
			    value, pct + 2);
			nvcc_strv_add(sv, built);
		} else {
			nvcc_strv_add(sv, word);
		}
	}
	free(built);
	free(copy);
}

/*
 * Add "prefix item" for each comma separated item of a list: -Xcompiler
 * a,b becomes -Xarch_host a -Xarch_host b.
 * Time: O(list).  Space: O(list).
 */
void
nvcc_strv_add_pairs(struct nvcc_strv *sv, const char *prefix, const char *list)
{
	char *copy = nvcc_strdup(list);
	char *save = NULL, *item;

	for (item = strtok_r(copy, ",", &save); item != NULL;
	    item = strtok_r(NULL, ",", &save)) {
		if (*prefix != '\0')
			nvcc_strv_add(sv, prefix);
		nvcc_strv_add(sv, item);
	}
	free(copy);
}

/* The options with which the host compiler answers a question and stops: its
 * version.  They reach clang as they are, since behind -Xarch_host clang
 * would take them for a flag of the compile and go on to read the inputs. */
static const char *const host_queries[] = {
	"--version", "-dumpversion", "-dumpfullversion", "-dumpmachine",
};

static int
is_host_query(const char *word)
{
	size_t i;

	for (i = 0; i < sizeof(host_queries) / sizeof(host_queries[0]); i++)
		if (strcmp(word, host_queries[i]) == 0)
			return (1);
	return (0);
}

/*
 * The words of -Xcompiler: a comma separated list whose items may hold blanks
 * (CMake projects pass their flags as one blank separated string).  A word
 * that asks the host compiler a question (is_host_query) is added to ASKS,
 * every other word to HOST as -Xarch_host word.
 * Time: O(list).  Space: O(list).
 */
void
nvcc_strv_add_host(struct nvcc_strv *host, struct nvcc_strv *asks,
    const char *list)
{
	char *copy = nvcc_strdup(list);
	char *save = NULL, *word;

	for (word = strtok_r(copy, ", \t", &save); word != NULL;
	    word = strtok_r(NULL, ", \t", &save)) {
		if (is_host_query(word)) {
			nvcc_strv_add(asks, word);
		} else {
			nvcc_strv_add(host, "-Xarch_host");
			nvcc_strv_add(host, word);
		}
	}
	free(copy);
}

/* Time: O(words).  Space: O(1). */
void
nvcc_strv_free(struct nvcc_strv *sv)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		free(sv->v[i]);
	free(sv->v);
	memset(sv, 0, sizeof(*sv));
}

/* True when a word needs quotes to be read back by a shell. */
static int
needs_quote(const char *w)
{
	if (*w == '\0')
		return (1);
	return (strspn(w, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
	    "0123456789_-+=./,:@%^") != strlen(w));
}

/*
 * Write the words of a command, separated by blanks and quoted so that a
 * shell reads the same words back.
 * Time: O(total length).  Space: O(1).
 */
void
nvcc_words_print(FILE *out, const struct nvcc_strv *argv)
{
	size_t i;
	const char *c;

	for (i = 0; i < argv->n; i++) {
		if (i != 0)
			fputc(' ', out);
		if (!needs_quote(argv->v[i])) {
			fputs(argv->v[i], out);
			continue;
		}
		fputc('\'', out);
		for (c = argv->v[i]; *c != '\0'; c++) {
			if (*c == '\'')
				fputs("'\\''", out);
			else
				fputc(*c, out);
		}
		fputc('\'', out);
	}
}
