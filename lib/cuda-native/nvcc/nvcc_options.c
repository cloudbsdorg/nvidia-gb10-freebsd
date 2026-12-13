/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_options.c - the option table of nvcc: one row per option, with the
 * kind that says how the driver handles it.  nvcc(1) documents every row
 * under its kind; the test suite checks that each row has a test and a
 * manual entry.  An option that is not in the table is refused, never
 * guessed.
 */

#include <string.h>

#include "nvcc.h"

#define NO_ALIAS NULL
#define NVCC_PHASE_NONE NVCC_PHASE_LINK

/* The way out of the options that need a device linker, which clang's CUDA
 * mode does not have yet. */
#define RDC_REFUSED \
	"separate device compilation is not supported yet; build with " \
	"-rdc=false (the default) and without -dc and -dlink"

/* One row of nvcc_options.def. */
#define NVCC_ROW(n, a, k, ar, ac, ph, t) \
	{ n, a, NVCC_OPT_##k, NVCC_ARITY_##ar, NVCC_ACT_##ac, NVCC_PHASE_##ph, t },

const struct nvcc_option nvcc_options[] = {
#include "nvcc_options.def"
};

const size_t nvcc_option_count = sizeof(nvcc_options) / sizeof(nvcc_options[0]);

/* The name of a kind, as nvcc(1) and --help call it. */
static const char *const kind_names[NVCC_OPT_KIND_COUNT] = {
	[NVCC_OPT_PHASE] = "phase",
	[NVCC_OPT_PASS] = "pass",
	[NVCC_OPT_MAP] = "map",
	[NVCC_OPT_HOST] = "host",
	[NVCC_OPT_PTXAS] = "ptxas",
	[NVCC_OPT_FATBIN] = "fatbin",
	[NVCC_OPT_ACCEPT] = "accept",
	[NVCC_OPT_REFUSE] = "refuse",
};

const char *
nvcc_kind_name(enum nvcc_option_kind kind)
{
	return (kind < NVCC_OPT_KIND_COUNT ? kind_names[kind] : "unknown");
}

/* Time: O(1).  Space: O(1). */
static int
same(const char *name, const char *arg)
{
	return (name != NULL && strcmp(name, arg) == 0);
}

/*
 * Match "name=value" or "alias=value": the length of the name when the
 * argument starts with it and an equals sign, else 0.
 * Time: O(name).  Space: O(1).
 */
static size_t
equals_form(const char *name, const char *arg)
{
	size_t len;

	if (name == NULL)
		return (0);
	len = strlen(name);
	return (strncmp(arg, name, len) == 0 && arg[len] == '=' ? len + 1 : 0);
}

/*
 * The value of a row that takes one, from the argument or the next one.
 * Time: O(1).  Space: O(1).
 */
static void
take_value(const struct nvcc_option *o, int argc, char **argv, int i,
    struct nvcc_match *m)
{
	if (i + 1 >= argc)
		nvcc_fail("option %s needs a value; nvcc --help lists the options", argv[i]);
	m->value = argv[i + 1];
	m->used_next = 1;
	m->opt = o;
}

/*
 * Find the row for argv[i].  Four passes keep the longest spelling first: an
 * exact name or alias, then "name=value", then a one-letter option with
 * its value attached (-DNAME), then a prefix row (-Wall).
 * Time: O(rows).  Space: O(1).
 */
int
nvcc_option_find(int argc, char **argv, int i, struct nvcc_match *m)
{
	const char *a = argv[i];
	size_t r, n;

	memset(m, 0, sizeof(*m));
	for (r = 0; r < nvcc_option_count; r++) {
		const struct nvcc_option *o = &nvcc_options[r];

		if (o->arity == NVCC_ARITY_PREFIX)
			continue;
		if (!same(o->name, a) && !same(o->alias, a))
			continue;
		if (o->arity == NVCC_ARITY_VALUE)
			take_value(o, argc, argv, i, m);
		else
			m->opt = o;
		return (1);
	}
	for (r = 0; r < nvcc_option_count; r++) {
		const struct nvcc_option *o = &nvcc_options[r];

		if (o->arity != NVCC_ARITY_VALUE)
			continue;
		n = equals_form(o->name, a);
		if (n == 0)
			n = equals_form(o->alias, a);
		if (n != 0) {
			m->opt = o;
			m->value = a + n;
			return (1);
		}
	}
	for (r = 0; r < nvcc_option_count; r++) {
		const struct nvcc_option *o = &nvcc_options[r];

		if (o->arity == NVCC_ARITY_VALUE && strlen(o->name) == 2 &&
		    strncmp(a, o->name, 2) == 0 && a[2] != '\0') {
			m->opt = o;
			m->value = a + 2;
			return (1);
		}
	}
	for (r = 0; r < nvcc_option_count; r++) {
		const struct nvcc_option *o = &nvcc_options[r];

		if (o->arity == NVCC_ARITY_PREFIX &&
		    strncmp(a, o->name, strlen(o->name)) == 0 &&
		    a[strlen(o->name)] != '\0') {
			m->opt = o;
			return (1);
		}
	}
	return (0);
}

/*
 * Write one spelling list "name, alias <value>".
 * Time: O(1).  Space: O(1).
 */
static void
print_row(FILE *out, const struct nvcc_option *o)
{
	char spelled[160];
	const char *tail = o->arity == NVCC_ARITY_VALUE ? " <value>" :
	    o->arity == NVCC_ARITY_PREFIX ? "..." : "";

	snprintf(spelled, sizeof(spelled), "%s%s%s%s", o->name,
	    o->alias != NULL ? ", " : "", o->alias != NULL ? o->alias : "", tail);
	fprintf(out, "  %-52s %s\n", spelled, o->text != NULL ? o->text : "");
}

/* Time: O(kinds x rows).  Space: O(1). */
void
nvcc_print_help(FILE *out)
{
	int k;
	size_t r;

	fprintf(out,
	    "usage: nvcc [options] file...\n"
	    "       nvcc --version [--json]\n"
	    "       nvcc -h | --help\n"
	    "nvcc, the BSD Native CUDA compiler driver, turns an nvcc command line into clang command lines; see nvcc(1).\n"
	    "Every option is in one of these kinds; an option not listed is refused.\n"
	    "A pass row is given to clang as written, a map row is rewritten into the\n"
	    "clang text shown, an accept row has no effect, a refuse row exits 2.\n"
	    "Exit: 0 done, 2 refused or bad usage, else the status of the failed step.\n");
	for (k = 0; k < NVCC_OPT_KIND_COUNT; k++) {
		fprintf(out, "\n%s options:\n", nvcc_kind_name((enum nvcc_option_kind)k));
		for (r = 0; r < nvcc_option_count; r++)
			if ((int)nvcc_options[r].kind == k)
				print_row(out, &nvcc_options[r]);
	}
}
