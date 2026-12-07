/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The declarations of the PTX scan: the type of a declaration, its
 * modifiers, its alignment and its array part.  A declaration is read by
 * the module scope (a global) and by a kernel (a parameter), and both need
 * the same reading.
 */
#include <string.h>

#include "cuda_internal.h"
#include "cuda_ptx_internal.h"

/* The largest .align a declaration may ask for, in bytes. */
#define CUDA_PTX_ALIGN_MAX 4096
/* The most elements a declared array may have. */
#define CUDA_PTX_ARRAY_COUNT_MAX (1UL << 31)

/* The size of a PTX base type in bytes, 0 when it is not one. */
static unsigned
type_size(const cuda_ptx_token *t)
{
	static const struct {
		const char *name;
		unsigned size;
	} types[] = {
		{ ".b8", 1 }, { ".u8", 1 }, { ".s8", 1 },
		{ ".b16", 2 }, { ".u16", 2 }, { ".s16", 2 }, { ".f16", 2 },
		{ ".bf16", 2 },
		{ ".b32", 4 }, { ".u32", 4 }, { ".s32", 4 }, { ".f32", 4 },
		{ ".f16x2", 4 }, { ".bf16x2", 4 },
		{ ".b64", 8 }, { ".u64", 8 }, { ".s64", 8 }, { ".f64", 8 }
	};
	size_t i;

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		if (cuda_ptx_is(t, types[i].name))
			return (types[i].size);
	return (0);
}

/* The word after .align: a power of two. */
static int
read_align(cuda_ptx_scan_state *sc, cuda_ptx_decl *d)
{
	cuda_ptx_token t;
	unsigned long v;

	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (cuda_ptx_parse_uint(&t, &v) != 0 || v == 0 || v > CUDA_PTX_ALIGN_MAX ||
	    (v & (v - 1)) != 0)
		return (cuda_ptx_fail(sc, t.line,
		    "the .align value is not a power of two"));
	d->align = (unsigned)v;
	return (0);
}

static const char *const decl_modifiers[] = {
	".ptr", ".global", ".const", ".shared", ".local", ".visible", ".weak",
	".managed", NULL
};

/* The modifiers and the type of a declaration; the token after the type is
 * not read. */
static int
read_type(cuda_ptx_scan_state *sc, cuda_ptx_decl *d)
{
	cuda_ptx_token t;

	for (;;) {
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
		if (cuda_ptx_is(&t, ".extern"))
			d->extern_ = 1;
		else if (cuda_ptx_is(&t, ".align")) {
			if (read_align(sc, d) != 0)
				return (-1);
		} else if (!cuda_ptx_is_any(&t, decl_modifiers)) {
			d->elem = type_size(&t);
			if (d->elem == 0)
				return (cuda_ptx_fail(sc, t.line,
				    "a type is expected here (found '%.*s')",
				    (int)t.n, t.s));
			return (0);
		}
	}
}

/* More modifiers, then the name; the name token comes back in *t. */
static int
read_name(cuda_ptx_scan_state *sc, cuda_ptx_decl *d, cuda_ptx_token *t)
{
	for (;;) {
		if (cuda_ptx_next_token(sc, t) != 0)
			return (-1);
		if (cuda_ptx_is(t, ".align")) {
			if (read_align(sc, d) != 0)
				return (-1);
		} else if (!cuda_ptx_is_any(t, decl_modifiers)) {
			return (cuda_ptx_copy_name(sc, t, d->name));
		}
	}
}

/* The array part "[N]" or "[]" after the name; *t is the token after the
 * name and comes back as the token after the array. */
static int
read_array(cuda_ptx_scan_state *sc, cuda_ptx_decl *d, cuda_ptx_token *t)
{
	if (t->punct != '[')
		return (0);
	if (cuda_ptx_next_token(sc, t) != 0)
		return (-1);
	if (t->punct == ']') {
		d->unsized = 1;
	} else {
		if (cuda_ptx_parse_uint(t, &d->count) != 0 || d->count == 0 ||
		    d->count > CUDA_PTX_ARRAY_COUNT_MAX)
			return (cuda_ptx_fail(sc, t->line,
			    "the array size is not a number in range"));
		if (cuda_ptx_next_token(sc, t) != 0)
			return (-1);
		if (t->punct != ']')
			return (cuda_ptx_fail(sc, t->line, "']' is expected"));
	}
	return (cuda_ptx_next_token(sc, t));
}

int
cuda_ptx_read_decl(cuda_ptx_scan_state *sc, cuda_ptx_decl *d, cuda_ptx_token *end)
{
	cuda_ptx_token t;

	memset(d, 0, sizeof(*d));
	d->count = 1;
	if (read_type(sc, d) != 0 || read_name(sc, d, &t) != 0)
		return (-1);
	if (cuda_ptx_next_token(sc, &t) != 0 || read_array(sc, d, &t) != 0)
		return (-1);
	if (t.punct == '=') {
		d->initialized = 1;
		/* skip the initializer up to the end of the statement */
		do {
			if (cuda_ptx_next_token(sc, &t) != 0)
				return (-1);
		} while (t.punct != ';' && t.punct != -1);
	}
	*end = t;
	return (0);
}
