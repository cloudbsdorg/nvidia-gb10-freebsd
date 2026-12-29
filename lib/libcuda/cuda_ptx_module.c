/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The module scope of the PTX scan: the directives a module holds outside
 * its kernels, the globals it declares and the device functions it skips.
 * The scan is a scan, not a parser: what it does not need is skipped, and
 * what it refuses it refuses with the line.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_ptx_internal.h"

/* The pointer widths PTX has: only 64 is supported. */
#define CUDA_PTX_ADDR_BITS_32 32
#define CUDA_PTX_ADDR_BITS_64 64

/* The declaration of a reference ends where cuda_ptx_read_decl stopped. */
static int
skip_to_end(cuda_ptx_scan_state *sc, const cuda_ptx_token *endt)
{
	if (endt->punct == ';' || endt->punct == -1)
		return (0);
	return (cuda_ptx_fail(sc, endt->line, "';' is expected"));
}

static int
scan_global(cuda_ptx_scan_state *sc, int is_extern, int is_const)
{
	cuda_ptx_decl d;
	cuda_ptx_token endt;
	cuda_ptx_global *grown, *g;
	unsigned i;

	if (cuda_ptx_read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (is_extern || d.extern_ || (d.unsized && !d.initialized))
		return (skip_to_end(sc, &endt));
	if (!d.initialized && endt.punct != ';')
		return (cuda_ptx_fail(sc, endt.line, "';' is expected after the "
		    "global %s", d.name));
	for (i = 0; i < sc->info->nglobals; i++)
		if (strcmp(sc->info->globals[i].name, d.name) == 0)
			return (cuda_ptx_fail(sc, endt.line, "the global %s is "
			    "defined twice", d.name));
	grown = cuda_ptx_grow(sc->info->globals, sc->info->nglobals, sizeof(*grown),
	    CUDA_PTX_MAX_GLOBALS);
	if (grown == NULL)
		return (cuda_ptx_fail(sc, endt.line, "the module holds more than %d "
		    "globals", CUDA_PTX_MAX_GLOBALS));
	sc->info->globals = grown;
	g = &grown[sc->info->nglobals++];
	memset(g, 0, sizeof(*g));
	memcpy(g->name, d.name, sizeof(d.name));
	g->size = (size_t)d.elem * d.count;
	g->initialized = d.initialized;
	g->is_const = is_const;
	if (d.initialized) {
		g->init_begin = endt.s - sc->start;
		return (cuda_ptx_initializer(sc, &d, g));
	}
	return (0);
}

/* Skip a device function: to the end of its body or of its prototype. */
static int
skip_func(cuda_ptx_scan_state *sc)
{
	unsigned depth = 0;
	cuda_ptx_token t;

	for (;;) {
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == -1)
			return (cuda_ptx_fail(sc, t.line, "a function is not "
			    "closed"));
		if (t.punct == '{') {
			depth++;
		} else if (t.punct == '}') {
			if (depth <= 1)
				return (0);
			depth--;
		} else if (t.punct == ';' && depth == 0) {
			return (0);
		}
	}
}

/* Skip to the end of the statement. */
static int
skip_statement(cuda_ptx_scan_state *sc)
{
	cuda_ptx_token t;

	do {
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
	} while (t.punct != ';' && t.punct != -1);
	return (0);
}

/* ---- the directives of the module scope ---------------------------------- */

/* The version of the PTX text, "major.minor", as major * 10 + minor. */
static unsigned
ptx_version_of(const char *text)
{
	char *end = NULL;
	unsigned long major = strtoul(text, &end, 10), minor = 0;

	if (end != NULL && *end == '.')
		minor = strtoul(end + 1, NULL, 10);
	return ((unsigned)(major * 10 + minor));
}

static int
dir_version(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	cuda_ptx_token t;

	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (t.punct != 0 || !isdigit((unsigned char)t.s[0]))
		return (cuda_ptx_fail(sc, t.line, "the .version has no value"));
	st->have_version = 1;
	sc->info->ptx_version = ptx_version_of(t.s);
	return (0);
}

static int
dir_target(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	cuda_ptx_token t, n;
	const char *save;
	unsigned line;

	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (t.punct != 0)
		return (cuda_ptx_fail(sc, t.line, "the .target names no "
		    "architecture"));
	for (;;) {
		save = sc->p;
		line = sc->line;
		if (cuda_ptx_next_token(sc, &n) != 0)
			return (-1);
		if (n.punct != ',') {
			sc->p = save;
			sc->line = line;
			break;
		}
		if (cuda_ptx_next_token(sc, &n) != 0)
			return (-1);
	}
	st->have_target = 1;
	return (0);
}

static int
dir_address_size(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	unsigned long v;
	cuda_ptx_token t;

	(void)st;
	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (cuda_ptx_parse_uint(&t, &v) != 0 ||
	    (v != CUDA_PTX_ADDR_BITS_32 && v != CUDA_PTX_ADDR_BITS_64))
		return (cuda_ptx_fail(sc, t.line, "the address size is not 32 or "
		    "64"));
	if (v != CUDA_PTX_ADDR_BITS_64)
		return (cuda_ptx_fail(sc, t.line, "only 64-bit PTX is supported"));
	return (0);
}

static int
dir_entry(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	(void)st;
	return (cuda_ptx_scan_entry(sc));
}

static int
dir_func(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	(void)st;
	return (skip_func(sc));
}

static int
dir_global(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	return (scan_global(sc, st->is_extern, 0));
}

static int
dir_const(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	return (scan_global(sc, st->is_extern, 1));
}

/* .file has no ';': it ends with its line. */
static int
dir_file(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	(void)st;
	while (sc->p < sc->end && *sc->p != '\n')
		sc->p++;
	return (0);
}

/* A module-scope .shared counts toward every kernel. */
static int
dir_shared(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	cuda_ptx_decl d;
	cuda_ptx_token endt;

	(void)st;
	if (cuda_ptx_read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (d.initialized)
		return (cuda_ptx_fail(sc, endt.line, "shared initializer"));
	if (d.unsized || d.extern_)
		return (0);
	if (!cuda_ptx_shared_add(&sc->module_shared, &d))
		return (cuda_ptx_fail(sc, endt.line, "the shared memory of the "
		    "module is too large"));
	return (0);
}

static int
dir_pragma(cuda_ptx_scan_state *sc, cuda_ptx_module_state *st)
{
	(void)st;
	return (skip_statement(sc));
}

/* Declarations the scan does not need: skipped to their ';'. */
static const char *const skipped_module[] = {
	".local", ".alias", ".common", ".texref", ".samplerref", ".surfref",
	NULL
};

static const struct {
	const char *name;
	int (*handler)(cuda_ptx_scan_state *, cuda_ptx_module_state *);
} directives[] = {
	{ ".version", dir_version }, { ".target", dir_target },
	{ ".address_size", dir_address_size }, { ".entry", dir_entry },
	{ ".func", dir_func }, { ".global", dir_global },
	{ ".const", dir_const }, { ".pragma", dir_pragma },
	{ ".file", dir_file }, { ".shared", dir_shared },
	{ ".section", dir_func }
};

/* One directive of the module scope: 0 handled, -1 error. */
int
cuda_ptx_module_directive(cuda_ptx_scan_state *sc, const cuda_ptx_token *t, cuda_ptx_module_state *st)
{
	size_t i;

	if (cuda_ptx_is(t, ".visible") || cuda_ptx_is(t, ".weak"))
		return (0);	/* linkage: the next directive says what */
	if (cuda_ptx_is(t, ".extern")) {
		st->is_extern = 1;
		return (0);
	}
	if (cuda_ptx_is_any(t, skipped_module))
		return (skip_statement(sc));
	for (i = 0; i < sizeof(directives) / sizeof(directives[0]); i++)
		if (cuda_ptx_is(t, directives[i].name)) {
			int rc = directives[i].handler(sc, st);

			st->is_extern = 0;
			return (rc);
		}
	return (cuda_ptx_fail(sc, t->line, "unexpected '%.*s' at module scope",
	    (int)t->n, t->s));
}

/* The module-scope shared memory is part of every kernel's. */
int
cuda_ptx_add_module_shared(cuda_ptx_scan_state *sc)
{
	unsigned i;
	uint64_t total;

	for (i = 0; i < sc->info->nentries; i++) {
		total = sc->info->entries[i].static_shared + sc->module_shared;
		if (total > CUDA_PTX_SHARED_TOTAL_MAX)
			return (cuda_ptx_fail(sc, 1, "the shared memory of the "
			    "kernel %s is too large",
			    sc->info->entries[i].name));
		sc->info->entries[i].static_shared = (unsigned)total;
	}
	return (0);
}
