/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the PTX scan share: the state of the scan, the token it
 * reads and the declaration it reads.  The concerns are one file each:
 * cuda_ptx_lex.c (the tokens), cuda_ptx_decl.c (the declarations),
 * cuda_ptx_entry.c (the kernels), cuda_ptx_module.c (the module scope) and
 * cuda_ptx.c (the scan itself).
 */
#ifndef CUDA_NATIVE_CUDA_PTX_INTERNAL_H_
#define CUDA_NATIVE_CUDA_PTX_INTERNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"

/* The most static shared memory a kernel may declare.  The module scope and
 * the body of a kernel weigh on the same limit. */
#define CUDA_PTX_SHARED_TOTAL_MAX (1UL << 30)

/* The state of the scan. */
typedef struct cuda_ptx_scan_state {
	const char *start;
	const char *p;
	const char *end;
	unsigned line;
	cuda_ptx_info *info;
	/* The .shared declarations of the module scope: every kernel sees
	 * them. */
	uint64_t module_shared;
} cuda_ptx_scan_state;

/* A token: an identifier / directive (".entry", "_Z3foo", "%r1") or a
 * single punctuation byte.  The text is a pointer into the module. */
typedef struct cuda_ptx_token {
	const char *s;
	size_t n;
	unsigned line;
	int punct;	/* the byte, or 0 for a word, -1 at the end */
} cuda_ptx_token;

/* One declaration: [.extern] [.align N] .type name [ [N] ] [= ...]. */
typedef struct cuda_ptx_decl {
	unsigned align;
	unsigned elem;
	unsigned long count;
	int unsized;
	int extern_;
	bool initialized;
	bool array;
	cuda_ptx_token type;
	char name[CUDA_PTX_NAME_MAX];
} cuda_ptx_decl;

/* The state of the module-scope loop. */
typedef struct cuda_ptx_module_state {
	int have_version;
	int have_target;
	int is_extern;
} cuda_ptx_module_state;

/* The value rounded up to a multiple of the alignment. */
static inline uint64_t
cuda_ptx_align_up(uint64_t value, unsigned align)
{
	return ((value + align - 1) / align * align);
}

/* The bytes a shared declaration adds to a total: the array is rounded up
 * to its alignment first, and the alignment of a declaration that names
 * none is the size of its element.  Returns 1 and writes the new total,
 * or 0 and leaves the total as it was when the total would pass the
 * limit. */
static inline int
cuda_ptx_shared_add(uint64_t *total, const cuda_ptx_decl *d)
{
	uint64_t base, aligned, added;
	unsigned align = d->align != 0 ? d->align : d->elem;

	base = *total;
	aligned = cuda_ptx_align_up(base, align);
	added = (uint64_t)d->elem * d->count;
	if (aligned > CUDA_PTX_SHARED_TOTAL_MAX ||
	    added > CUDA_PTX_SHARED_TOTAL_MAX - aligned)
		return (0);
	*total = aligned + added;
	return (1);
}

/* Make room for one more element of an array.  Null when the array holds
 * as many elements as the limit allows, or when the memory is gone. */
static inline void *
cuda_ptx_grow(void *array, unsigned count, size_t size, unsigned limit)
{
	if (count >= limit)
		return (NULL);
	return (realloc(array, (size_t)(count + 1) * size));
}

/* The failure of the scan, with the line it is on. */
int cuda_ptx_fail(cuda_ptx_scan_state *sc, unsigned line, const char *fmt, ...);
/* The next token of the module. */
int cuda_ptx_next_token(cuda_ptx_scan_state *sc, cuda_ptx_token *t);
/* Is the token that word?  Is it one of these words? */
int cuda_ptx_is(const cuda_ptx_token *t, const char *text);
int cuda_ptx_is_any(const cuda_ptx_token *t, const char *const *names);
/* The number the token holds, or -1. */
int cuda_ptx_parse_uint(const cuda_ptx_token *t, unsigned long *value);
/* The name the token holds. */
int cuda_ptx_copy_name(cuda_ptx_scan_state *sc, const cuda_ptx_token *t, char *name);
/* Read one declaration.  The token that ends it comes back in *end: ';' for
 * a global or shared variable, '=' for an initializer, ',' or ')' for a
 * parameter, and -1 at the end of the module. */
int cuda_ptx_read_decl(cuda_ptx_scan_state *sc, cuda_ptx_decl *d, cuda_ptx_token *end);
/* Read the literal values after '=' and consume the semicolon. */
int cuda_ptx_initializer(cuda_ptx_scan_state *, const cuda_ptx_decl *,
    cuda_ptx_global *);
/* Read one kernel of the module. */
int cuda_ptx_scan_entry(cuda_ptx_scan_state *sc);
/* One directive of the module scope. */
int cuda_ptx_module_directive(cuda_ptx_scan_state *sc, const cuda_ptx_token *t,
    cuda_ptx_module_state *st);
/* The module-scope shared memory is part of every kernel's. */
int cuda_ptx_add_module_shared(cuda_ptx_scan_state *sc);

#endif
