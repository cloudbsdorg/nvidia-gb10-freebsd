/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The kernels of the PTX scan: the parameter list of a kernel, the
 * directives between it and the body (.maxntid, .reqntid, .pragma) and the
 * body itself.  The body is skipped, with its braces balanced; only the
 * .shared declarations of it are read, because they weigh on the kernel.
 */
#include <stdint.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_ptx_internal.h"

/* The most a .maxntid or .reqntid dimension may be. */
#define CUDA_PTX_NTID_DIM_MAX 65535
/* .maxntid and .reqntid name up to three dimensions: x, y, z. */
#define CUDA_PTX_NTID_DIMS 3

/* Add one parameter of the kernel at the next offset its alignment allows. */
static int
add_param(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry, cuda_ptx_decl *d,
    const cuda_ptx_token *endt, unsigned *offset)
{
	cuda_ptx_param *params;
	unsigned size;

	if (d->unsized || d->initialized || d->extern_)
		return (cuda_ptx_fail(sc, endt->line, "the parameter %s has no size "
		    "or an initializer", d->name));
	if (endt->punct != ',' && endt->punct != ')')
		return (cuda_ptx_fail(sc, endt->line, "',' or ')' is expected after "
		    "the parameter %s", d->name));
	if (d->count > CUDA_PTX_PARAM_BYTES_MAX / d->elem)
		return (cuda_ptx_fail(sc, endt->line, "the parameter %s is larger "
		    "than %d bytes", d->name, CUDA_PTX_PARAM_BYTES_MAX));
	size = d->elem * (unsigned)d->count;
	if (d->align < d->elem)
		d->align = d->elem;
	params = cuda_ptx_grow(entry->params, entry->nparams, sizeof(*params),
	    CUDA_PTX_MAX_PARAMS);
	if (params == NULL)
		return (cuda_ptx_fail(sc, endt->line, "the kernel holds more than "
		    "%d parameters", CUDA_PTX_MAX_PARAMS));
	entry->params = params;
	*offset = (unsigned)cuda_ptx_align_up(*offset, d->align);
	if (*offset > CUDA_PTX_PARAM_BYTES_MAX ||
	    size > CUDA_PTX_PARAM_BYTES_MAX - *offset)
		return (cuda_ptx_fail(sc, endt->line, "the parameters of %s weigh "
		    "more than %d bytes", entry->name,
		    CUDA_PTX_PARAM_BYTES_MAX));
	params[entry->nparams].offset = *offset;
	params[entry->nparams].size = size;
	params[entry->nparams].align = d->align;
	entry->nparams++;
	*offset += size;
	return (0);
}

/* The parameter list, after its '(' up to and including its ')'. */
static int
parse_params(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry)
{
	unsigned offset = 0;
	cuda_ptx_token t, endt;
	cuda_ptx_decl d;

	for (;;) {
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == ')')
			break;
		if (!cuda_ptx_is(&t, ".param"))
			return (cuda_ptx_fail(sc, t.line, ".param is expected in "
			    "the kernel's parameter list"));
		if (cuda_ptx_read_decl(sc, &d, &endt) != 0 ||
		    add_param(sc, entry, &d, &endt, &offset) != 0)
			return (-1);
		if (endt.punct == ')')
			break;
	}
	entry->param_bytes = offset;
	return (0);
}

/* .maxntid / .reqntid: one to three thread counts; *t is the token after. */
static int
parse_ntid(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry, cuda_ptx_token *t, int exact)
{
	unsigned long prod = 1, v;
	unsigned dims[CUDA_PTX_NTID_DIMS] = { 1, 1, 1 };
	int n = 0;

	do {
		if (cuda_ptx_next_token(sc, t) != 0)
			return (-1);
		if (cuda_ptx_parse_uint(t, &v) != 0 || v == 0 ||
		    v > CUDA_PTX_NTID_DIM_MAX)
			return (cuda_ptx_fail(sc, t->line, "a thread count is not a "
			    "number in range"));
		prod *= v;
		dims[n] = (unsigned)v;
		n++;
		if (cuda_ptx_next_token(sc, t) != 0)
			return (-1);
	} while (t->punct == ',' && n < CUDA_PTX_NTID_DIMS);
	if (exact) {
		memcpy(entry->req_block, dims, sizeof(dims));
		entry->have_req = 1;
	} else {
		entry->max_threads = prod > UINT32_MAX ? UINT32_MAX :
		    (unsigned)prod;
	}
	return (0);
}

static const char *const skipped_directives[] = {
	".minnctapersm", ".maxnreg", ".maxclusterrank", NULL
};

/* The directives between the parameter list and the body; the token that
 * ends them comes back in *t. */
static int
parse_directives(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry, cuda_ptx_token *t)
{
	int rc;

	if (cuda_ptx_next_token(sc, t) != 0)
		return (-1);
	for (;;) {
		if (cuda_ptx_is(t, ".maxntid") || cuda_ptx_is(t, ".reqntid"))
			rc = parse_ntid(sc, entry, t, cuda_ptx_is(t, ".reqntid"));
		else if (cuda_ptx_is_any(t, skipped_directives))
			rc = cuda_ptx_next_token(sc, t) == 0 ?
			    cuda_ptx_next_token(sc, t) : -1;
		else if (cuda_ptx_is(t, ".pragma")) {
			do {
				rc = cuda_ptx_next_token(sc, t);
			} while (rc == 0 && t->punct != ';' && t->punct != -1);
			rc = rc == 0 ? cuda_ptx_next_token(sc, t) : -1;
		} else
			return (0);
		if (rc != 0)
			return (-1);
	}
}

/* A .shared declaration in the body adds its bytes to the kernel. */
static int
body_shared(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry)
{
	cuda_ptx_decl d;
	cuda_ptx_token endt;
	uint64_t total;

	if (cuda_ptx_read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (d.initialized)
		return (cuda_ptx_fail(sc, endt.line, "shared initializer"));
	if (d.unsized || d.extern_)
		return (0);
	if (d.count > CUDA_PTX_SHARED_TOTAL_MAX / d.elem)
		return (cuda_ptx_fail(sc, endt.line, "the shared array %s is too "
		    "large", d.name));
	total = entry->static_shared;
	if (!cuda_ptx_shared_add(&total, &d))
		return (cuda_ptx_fail(sc, endt.line, "the shared memory of the "
		    "kernel %s is too large", entry->name));
	entry->static_shared = (unsigned)total;
	return (0);
}

/* The body, from after its '{' to its '}'. */
static int
scan_body(cuda_ptx_scan_state *sc, cuda_ptx_entry *entry, unsigned line)
{
	unsigned depth = 1;
	cuda_ptx_token t;

	while (depth > 0) {
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == -1)
			return (cuda_ptx_fail(sc, line, "the body of %s is not "
			    "closed", entry->name));
		if (t.punct == '{')
			depth++;
		else if (t.punct == '}')
			depth--;
		else if (cuda_ptx_is(&t, ".shared") && body_shared(sc, entry) != 0)
			return (-1);
	}
	return (0);
}

/* Make room for the next entry and name it. */
static int
new_entry(cuda_ptx_scan_state *sc, cuda_ptx_entry **entry)
{
	cuda_ptx_info *info = sc->info;
	cuda_ptx_entry *grown;
	cuda_ptx_token t;
	unsigned i;

	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	grown = cuda_ptx_grow(info->entries, info->nentries, sizeof(*grown),
	    CUDA_PTX_MAX_ENTRIES);
	if (grown == NULL)
		return (cuda_ptx_fail(sc, t.line, "the module holds more than %d "
		    "kernels", CUDA_PTX_MAX_ENTRIES));
	info->entries = grown;
	*entry = &grown[info->nentries];
	memset(*entry, 0, sizeof(**entry));
	if (cuda_ptx_copy_name(sc, &t, (*entry)->name) != 0)
		return (-1);
	for (i = 0; i < info->nentries; i++)
		if (strcmp(grown[i].name, (*entry)->name) == 0)
			return (cuda_ptx_fail(sc, t.line, "the kernel %s is defined "
			    "twice", (*entry)->name));
	/* The entry owns its parameter array from the first parameter on:
	 * count it now so that cuda_ptx_free frees it. */
	info->nentries++;
	return (0);
}

int
cuda_ptx_scan_entry(cuda_ptx_scan_state *sc)
{
	cuda_ptx_entry *entry;
	cuda_ptx_token t;

	if (new_entry(sc, &entry) != 0)
		return (-1);
	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (t.punct == '(') {
		if (parse_params(sc, entry) != 0)
			return (-1);
	} else {
		/* no list: the token read belongs to the directives */
		sc->p = t.s;
		sc->line = t.line;
	}
	if (parse_directives(sc, entry, &t) != 0)
		return (-1);
	if (t.punct == ';')
		return (cuda_ptx_fail(sc, t.line, "the kernel %s has no body",
		    entry->name));
	if (t.punct != '{')
		return (cuda_ptx_fail(sc, t.line, "'{' is expected to open the body "
		    "of %s", entry->name));
	return (scan_body(sc, entry, t.line));
}
