/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_options.c - the command line of ptxas.  Every option is a row of
 * one table with the way it takes its value, so the parser has one loop and
 * the manual and the usage name the same options.  An option that is not in
 * the table is refused, never guessed; after "--" every word is the input.
 */
#include <stdlib.h>
#include <string.h>

#include "cntool.h"
#include "nvfatbin_args.h"
#include "ptxas.h"

/* What an option does to the options of the run. */
enum ptxas_opt_id {
	OPT_HELP,
	OPT_VERSION,
	OPT_JSON,
	OPT_IGNORED,		/* clang passes it; it changes nothing here */
	OPT_DEBUG,
	OPT_LINEINFO,
	OPT_VERBOSE,
	OPT_PTX_ONLY,
	OPT_GPU_NAME,
	OPT_OUTPUT,
	OPT_MAXREG
};

/* How an option takes its value. */
enum ptxas_opt_arity {
	ARITY_NONE,		/* no value */
	ARITY_VALUE,		/* the next word, or after "=" */
	ARITY_OPT_BOOL		/* an optional "=true" or "=false" */
};

/* The spellings an option has: one dash, two dashes, or both. */
enum ptxas_opt_form {
	FORM_SHORT = 1,
	FORM_LONG = 2,
	FORM_BOTH = FORM_SHORT | FORM_LONG
};

struct ptxas_option {
	const char *name;	/* without the dashes */
	enum ptxas_opt_id id;
	enum ptxas_opt_arity arity;
	enum ptxas_opt_form form;
};

/* The table.  The spellings are the ones the NVIDIA manual documents and
 * the ones clang passes for a CUDA device compile. */
static const struct ptxas_option table[] = {
#define PTXAS_ROW(name, id, arity, form) { name, id, arity, form },
#include "ptxas_options.def"
#undef PTXAS_ROW
};

#define TABLE_ROWS (sizeof(table) / sizeof(table[0]))

/* The row an argument names, and where its "=value" starts (or NULL). */
static const struct ptxas_option *
find_option(const char *arg, const char **inline_value)
{
	size_t i, len, dashes = 0;

	*inline_value = NULL;
	while (arg[dashes] == '-')
		dashes++;
	if (dashes < 1 || dashes > 2)
		return NULL;
	for (i = 0; i < TABLE_ROWS; i++) {
		const struct ptxas_option *row = &table[i];

		len = strlen(row->name);
		if (!(row->form & (dashes == 1 ? FORM_SHORT : FORM_LONG)) ||
		    strncmp(arg + dashes, row->name, len) != 0)
			continue;
		if (arg[dashes + len] == '\0')
			return row;
		if (arg[dashes + len] == '=' && row->arity != ARITY_NONE) {
			*inline_value = arg + dashes + len + 1;
			return row;
		}
	}
	return NULL;
}

/* The value of -maxrregcount: 1 to 255. */
static unsigned long
parse_maxreg(const char *text)
{
	unsigned long value = 0;
	size_t i;

	if (text[0] == '\0' || strlen(text) > 3)
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "-maxrregcount takes a number from 1 to %lu: %s",
		    PTXAS_MAXREG_MAX, text);
	for (i = 0; text[i] != '\0'; i++) {
		if (text[i] < '0' || text[i] > '9')
			ptxas_fail(PTXAS_EXIT_REFUSED,
			    "-maxrregcount takes a number from 1 to %lu: %s",
			    PTXAS_MAXREG_MAX, text);
		value = value * 10 + (unsigned long)(text[i] - '0');
	}
	if (value < 1 || value > PTXAS_MAXREG_MAX)
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "-maxrregcount takes a number from 1 to %lu: %s",
		    PTXAS_MAXREG_MAX, text);
	return value;
}

static void
set_opt_level(struct ptxas_options *o, unsigned level)
{
	o->opt_level = level;
	o->opt_given = 1;
}

/* Apply one option that takes no value. */
static void
apply_flag(struct ptxas_options *o, enum ptxas_opt_id id)
{
	switch (id) {
	case OPT_HELP: o->help = 1; break;
	case OPT_VERSION: o->version = 1; break;
	case OPT_JSON: o->version_json = 1; break;
	case OPT_DEBUG: o->debug = 1; break;
	case OPT_LINEINFO: o->lineinfo = 1; break;
	case OPT_VERBOSE: o->verbose = 1; break;
	case OPT_PTX_ONLY: o->ptx_only_on_refusal = 1; break;
	default: break;
	}
}

/* Apply one option that takes a value. */
static void
apply_value(struct ptxas_options *o, const struct ptxas_option *opt,
    const char *value)
{
	validate_argument(value, "an option value");
	switch (opt->id) {
	case OPT_GPU_NAME: o->gpu_name = value; break;
	case OPT_OUTPUT: o->output = value; break;
	case OPT_MAXREG: o->maxrregcount = parse_maxreg(value); break;
	default: break;
	}
}

/* The optional boolean of --allow-expensive-optimizations. */
static void
check_bool(const char *name, const char *value)
{
	if (strcmp(value, "true") != 0 && strcmp(value, "false") != 0)
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "--%s takes true or false: %s", name, value);
}

/* --version stands alone; only --json may follow it. */
static void
check_version_use(int argc, char **argv)
{
	if (strcmp(argv[1], "--version") != 0)
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "--version must be the first argument");
	if (argc > 3 || (argc == 3 && strcmp(argv[2], "--json") != 0))
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "unexpected argument %s; only --json may follow --version",
		    argv[2]);
}

/* One word of the command line that is an option: apply it.  Returns the
 * index of the last word it used. */
static int
parse_option(struct ptxas_options *o, int argc, char **argv, int i)
{
	const char *arg = argv[i], *inline_value;
	const struct ptxas_option *opt;

	/* -O0 to -O3: the level is the digit. */
	if (arg[1] == 'O' && arg[2] >= '0' && arg[2] <= '3' && arg[3] == '\0') {
		set_opt_level(o, (unsigned)(arg[2] - '0'));
		return i;
	}
	opt = find_option(arg, &inline_value);
	if (opt == NULL)
		ptxas_fail(PTXAS_EXIT_REFUSED, "unsupported option "
		    "%s; not supported by ptxas; see nvptxas(1); use "
		    "-h for usage", arg);
	if (opt->arity == ARITY_NONE) {
		apply_flag(o, opt->id);
	} else if (opt->arity == ARITY_OPT_BOOL) {
		if (inline_value != NULL)
			check_bool(opt->name, inline_value);
	} else if (inline_value != NULL) {
		apply_value(o, opt, inline_value);
	} else {
		if (i + 1 >= argc)
			ptxas_fail(PTXAS_EXIT_REFUSED,
			    "option requires an argument: %s", arg);
		apply_value(o, opt, argv[++i]);
	}
	return i;
}

/* Time: O(arguments x table).  Space: O(1). */
void
ptxas_parse(int argc, char **argv, struct ptxas_options *o)
{
	int i, after_delimiter = 0;

	memset(o, 0, sizeof(*o));
	o->opt_level = PTXAS_OPT_LEVEL_DEFAULT;
	for (i = 1; i < argc && !o->help; i++) {
		const char *arg = argv[i];

		validate_argument(arg, "an argument");
		if (!after_delimiter && strcmp(arg, "--") == 0) {
			after_delimiter = 1;
		} else if (after_delimiter || arg[0] != '-' || arg[1] == '\0') {
			if (o->input != NULL)
				ptxas_fail(PTXAS_EXIT_REFUSED, "unexpected "
				    "argument %s; only one PTX input is "
				    "accepted", arg);
			o->input = arg;
		} else {
			i = parse_option(o, argc, argv, i);
		}
	}
	if (o->version_json && !o->version)
		ptxas_fail(PTXAS_EXIT_REFUSED,
		    "--json belongs to --version; use ptxas --version --json");
	if (o->version) {
		check_version_use(argc, argv);
		return;
	}
	if (o->help)
		return;
	if (o->gpu_name == NULL)
		ptxas_fail(PTXAS_EXIT_REFUSED, "--gpu-name is required");
	if (o->input == NULL)
		ptxas_fail(PTXAS_EXIT_REFUSED, "one PTX input is required");
	if (o->output == NULL)
		o->output = PTXAS_DEFAULT_OUTPUT;
}
