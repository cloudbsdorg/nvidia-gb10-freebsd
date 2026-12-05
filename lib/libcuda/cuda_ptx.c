/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The PTX scan.  libcuda does not compile PTX here: that is the job of the
 * compiler helper (cuda_compiler.c).  What the library itself must know is
 * what the CUDA driver API makes it answer without a compiler: which kernels
 * a module holds, how the parameters of a kernel are laid out in the
 * parameter buffer, which module globals there are and how big they are.
 * The scan reads those from the PTX text, following the PTX ISA (state
 * spaces, the .param declaration, .entry, .maxntid and .reqntid).
 *
 * It is a scan, not a parser: the instructions of a body are skipped (the
 * braces are balanced) and the full syntax check is the compiler's.  What
 * the scan does check, it refuses with the line.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "cuda_internal.h"


typedef struct scan {
	const char *p;
	const char *end;
	unsigned line;
	cuda_ptx_info *info;
	/* The .shared declarations of the module scope: every kernel sees
	 * them. */
	uint64_t module_shared;
} scan;

/* A token: an identifier / directive (".entry", "_Z3foo", "%r1") or a
 * single punctuation byte.  The text is a pointer into the module. */
typedef struct token {
	const char *s;
	size_t n;
	unsigned line;
	int punct;	/* the byte, or 0 for a word, -1 at the end */
} token;

/* The state of the module-scope loop. */
typedef struct module_state {
	int have_version;
	int have_target;
	int is_extern;
} module_state;

static int
fail(scan *sc, unsigned line, const char *fmt, ...)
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
skip_space(scan *sc)
{
	while (sc->p < sc->end && isspace((unsigned char)*sc->p)) {
		if (*sc->p == '\n')
			sc->line++;
		sc->p++;
	}
}

/* The largest .align a declaration may ask for, in bytes. */
#define ALIGN_MAX 4096
/* The most a .maxntid or .reqntid dimension may be. */
#define NTID_DIM_MAX 65535
/* .maxntid and .reqntid name up to three dimensions: x, y, z. */
#define NTID_DIMS 3
/* The most elements a declared array may have. */
#define ARRAY_COUNT_MAX (1UL << 31)
/* The two characters of a comment delimiter: slash-slash, slash-star, star-slash. */
#define COMMENT_DELIM_LEN 2
/* The pointer widths PTX has: only 64 is supported. */
#define PTX_ADDR_BITS_32 32
#define PTX_ADDR_BITS_64 64

/* Skip one comment if one starts here: 1 skipped, 0 none, -1 not closed. */
static int
skip_comment(scan *sc)
{
	unsigned start = sc->line;

	if (sc->end - sc->p < COMMENT_DELIM_LEN || sc->p[0] != '/')
		return (0);
	if (sc->p[1] == '/') {
		while (sc->p < sc->end && *sc->p != '\n')
			sc->p++;
		return (1);
	}
	if (sc->p[1] != '*')
		return (0);
	sc->p += COMMENT_DELIM_LEN;
	while (sc->end - sc->p >= COMMENT_DELIM_LEN && !(sc->p[0] == '*' && sc->p[1] == '/')) {
		if (*sc->p == '\n')
			sc->line++;
		sc->p++;
	}
	if (sc->end - sc->p < COMMENT_DELIM_LEN)
		return (fail(sc, start, "a comment is not closed"));
	sc->p += COMMENT_DELIM_LEN;
	return (1);
}

/* A string (pragma text) is one word. */
static int
read_string(scan *sc, token *t)
{
	t->s = sc->p++;
	while (sc->p < sc->end && *sc->p != '"' && *sc->p != '\n')
		sc->p++;
	if (sc->p >= sc->end || *sc->p != '"')
		return (fail(sc, t->line, "a string is not closed"));
	sc->p++;
	t->n = (size_t)(sc->p - t->s);
	t->punct = 0;
	return (0);
}

static int
next_token(scan *sc, token *t)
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

static int
is(const token *t, const char *text)
{
	return (t->punct == 0 && strlen(text) == t->n &&
	    memcmp(t->s, text, t->n) == 0);
}

static int
is_any(const token *t, const char *const *names)
{
	for (; *names != NULL; names++)
		if (is(t, *names))
			return (1);
	return (0);
}

/* The size of a PTX base type in bytes, 0 when it is not one. */
static unsigned
type_size(const token *t)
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
		if (is(t, types[i].name))
			return (types[i].size);
	return (0);
}

static int
parse_uint(const token *t, unsigned long *value)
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

static int
copy_name(scan *sc, const token *t, char *name)
{
	if (t->punct != 0 || t->n == 0 || t->n >= CUDA_PTX_NAME_MAX ||
	    !(isalpha((unsigned char)t->s[0]) || t->s[0] == '_' ||
	    t->s[0] == '$'))
		return (fail(sc, t->line, "a name is expected here"));
	memcpy(name, t->s, t->n);
	name[t->n] = '\0';
	return (0);
}

/* The most static shared memory a kernel may declare. */
#define SHARED_TOTAL_MAX (1UL << 30)

static unsigned
align_up(unsigned value, unsigned align)
{
	return ((value + align - 1) / align * align);
}

/* One declaration: [.extern] [.align N] .type name [ [N] ] [= ...]. */
typedef struct decl {
	unsigned align;
	unsigned elem;
	unsigned long count;
	int unsized;
	int extern_;
	int initialized;
	char name[CUDA_PTX_NAME_MAX];
} decl;

/* The word after .align: a power of two. */
static int
read_align(scan *sc, decl *d)
{
	token t;
	unsigned long v;

	if (next_token(sc, &t) != 0)
		return (-1);
	if (parse_uint(&t, &v) != 0 || v == 0 || v > ALIGN_MAX ||
	    (v & (v - 1)) != 0)
		return (fail(sc, t.line, "the .align value is not a power of "
		    "two"));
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
read_type(scan *sc, decl *d)
{
	token t;

	for (;;) {
		if (next_token(sc, &t) != 0)
			return (-1);
		if (is(&t, ".extern"))
			d->extern_ = 1;
		else if (is(&t, ".align")) {
			if (read_align(sc, d) != 0)
				return (-1);
		} else if (!is_any(&t, decl_modifiers)) {
			d->elem = type_size(&t);
			if (d->elem == 0)
				return (fail(sc, t.line, "a type is expected "
				    "here (found '%.*s')", (int)t.n, t.s));
			return (0);
		}
	}
}

/* More modifiers, then the name; the name token comes back in *t. */
static int
read_name(scan *sc, decl *d, token *t)
{
	for (;;) {
		if (next_token(sc, t) != 0)
			return (-1);
		if (is(t, ".align")) {
			if (read_align(sc, d) != 0)
				return (-1);
		} else if (!is_any(t, decl_modifiers)) {
			return (copy_name(sc, t, d->name));
		}
	}
}

/* The array part "[N]" or "[]" after the name; *t is the token after the
 * name and comes back as the token after the array. */
static int
read_array(scan *sc, decl *d, token *t)
{
	if (t->punct != '[')
		return (0);
	if (next_token(sc, t) != 0)
		return (-1);
	if (t->punct == ']') {
		d->unsized = 1;
	} else {
		if (parse_uint(t, &d->count) != 0 || d->count == 0 ||
		    d->count > ARRAY_COUNT_MAX)
			return (fail(sc, t->line, "the array size is not a "
			    "number in range"));
		if (next_token(sc, t) != 0)
			return (-1);
		if (t->punct != ']')
			return (fail(sc, t->line, "']' is expected"));
	}
	return (next_token(sc, t));
}

/* Read a declaration.  The token that ends it (';' for a global or a shared
 * variable, ',' or ')' for a parameter) is left in *end. */
static int
read_decl(scan *sc, decl *d, token *end)
{
	token t;

	memset(d, 0, sizeof(*d));
	d->count = 1;
	if (read_type(sc, d) != 0 || read_name(sc, d, &t) != 0)
		return (-1);
	if (next_token(sc, &t) != 0 || read_array(sc, d, &t) != 0)
		return (-1);
	if (t.punct == '=') {
		d->initialized = 1;
		/* skip the initializer up to the end of the statement */
		do {
			if (next_token(sc, &t) != 0)
				return (-1);
		} while (t.punct != ';' && t.punct != -1);
	}
	*end = t;
	return (0);
}

static void *
grow(void *array, unsigned count, size_t size, unsigned limit)
{
	if (count >= limit)
		return (NULL);
	return (realloc(array, (size_t)(count + 1) * size));
}

/* Add one parameter of the kernel at the next offset its alignment allows. */
static int
add_param(scan *sc, cuda_ptx_entry *entry, decl *d, const token *endt,
    unsigned *offset)
{
	cuda_ptx_param *params;
	unsigned size;

	if (d->unsized || d->initialized || d->extern_)
		return (fail(sc, endt->line, "the parameter %s has no size or "
		    "an initializer", d->name));
	if (endt->punct != ',' && endt->punct != ')')
		return (fail(sc, endt->line, "',' or ')' is expected after "
		    "the parameter %s", d->name));
	if (d->count > CUDA_PTX_PARAM_BYTES_MAX / d->elem)
		return (fail(sc, endt->line, "the parameter %s is larger than "
		    "%d bytes", d->name, CUDA_PTX_PARAM_BYTES_MAX));
	size = d->elem * (unsigned)d->count;
	if (d->align < d->elem)
		d->align = d->elem;
	params = grow(entry->params, entry->nparams, sizeof(*params),
	    CUDA_PTX_MAX_PARAMS);
	if (params == NULL)
		return (fail(sc, endt->line, "the kernel holds more than %d "
		    "parameters", CUDA_PTX_MAX_PARAMS));
	entry->params = params;
	*offset = align_up(*offset, d->align);
	if (*offset > CUDA_PTX_PARAM_BYTES_MAX ||
	    size > CUDA_PTX_PARAM_BYTES_MAX - *offset)
		return (fail(sc, endt->line, "the parameters of %s weigh more "
		    "than %d bytes", entry->name, CUDA_PTX_PARAM_BYTES_MAX));
	params[entry->nparams].offset = *offset;
	params[entry->nparams].size = size;
	params[entry->nparams].align = d->align;
	entry->nparams++;
	*offset += size;
	return (0);
}

/* The parameter list, after its '(' up to and including its ')'. */
static int
parse_params(scan *sc, cuda_ptx_entry *entry)
{
	unsigned offset = 0;
	token t, endt;
	decl d;

	for (;;) {
		if (next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == ')')
			break;
		if (!is(&t, ".param"))
			return (fail(sc, t.line, ".param is expected in the "
			    "kernel's parameter list"));
		if (read_decl(sc, &d, &endt) != 0 ||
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
parse_ntid(scan *sc, cuda_ptx_entry *entry, token *t, int exact)
{
	unsigned long prod = 1, v;
	unsigned dims[NTID_DIMS] = { 1, 1, 1 };
	int n = 0;

	do {
		if (next_token(sc, t) != 0)
			return (-1);
		if (parse_uint(t, &v) != 0 || v == 0 || v > NTID_DIM_MAX)
			return (fail(sc, t->line, "a thread count is not a "
			    "number in range"));
		prod *= v;
		dims[n] = (unsigned)v;
		n++;
		if (next_token(sc, t) != 0)
			return (-1);
	} while (t->punct == ',' && n < NTID_DIMS);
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
parse_directives(scan *sc, cuda_ptx_entry *entry, token *t)
{
	int rc;

	if (next_token(sc, t) != 0)
		return (-1);
	for (;;) {
		if (is(t, ".maxntid") || is(t, ".reqntid"))
			rc = parse_ntid(sc, entry, t, is(t, ".reqntid"));
		else if (is_any(t, skipped_directives))
			rc = next_token(sc, t) == 0 ? next_token(sc, t) : -1;
		else if (is(t, ".pragma")) {
			do {
				rc = next_token(sc, t);
			} while (rc == 0 && t->punct != ';' && t->punct != -1);
			rc = rc == 0 ? next_token(sc, t) : -1;
		} else
			return (0);
		if (rc != 0)
			return (-1);
	}
}

/* A .shared declaration in the body adds its bytes to the kernel. */
static int
body_shared(scan *sc, cuda_ptx_entry *entry)
{
	decl d;
	token endt;
	uint64_t total;

	if (read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (d.unsized || d.extern_)
		return (0);
	if (d.count > SHARED_TOTAL_MAX / d.elem)
		return (fail(sc, endt.line, "the shared array %s is too "
		    "large", d.name));
	if (d.align == 0)
		d.align = d.elem;
	total = (uint64_t)align_up(entry->static_shared, d.align) +
	    (uint64_t)d.elem * d.count;
	if (total > SHARED_TOTAL_MAX)
		return (fail(sc, endt.line, "the shared memory of the kernel "
		    "%s is too large", entry->name));
	entry->static_shared = (unsigned)total;
	return (0);
}

/* The body, from after its '{' to its '}'. */
static int
scan_body(scan *sc, cuda_ptx_entry *entry, unsigned line)
{
	unsigned depth = 1;
	token t;

	while (depth > 0) {
		if (next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == -1)
			return (fail(sc, line, "the body of %s is not closed",
			    entry->name));
		if (t.punct == '{')
			depth++;
		else if (t.punct == '}')
			depth--;
		else if (is(&t, ".shared") && body_shared(sc, entry) != 0)
			return (-1);
	}
	return (0);
}

/* Make room for the next entry and name it. */
static int
new_entry(scan *sc, cuda_ptx_entry **entry)
{
	cuda_ptx_info *info = sc->info;
	cuda_ptx_entry *grown;
	token t;
	unsigned i;

	if (next_token(sc, &t) != 0)
		return (-1);
	grown = grow(info->entries, info->nentries, sizeof(*grown),
	    CUDA_PTX_MAX_ENTRIES);
	if (grown == NULL)
		return (fail(sc, t.line, "the module holds more than %d "
		    "kernels", CUDA_PTX_MAX_ENTRIES));
	info->entries = grown;
	*entry = &grown[info->nentries];
	memset(*entry, 0, sizeof(**entry));
	if (copy_name(sc, &t, (*entry)->name) != 0)
		return (-1);
	for (i = 0; i < info->nentries; i++)
		if (strcmp(grown[i].name, (*entry)->name) == 0)
			return (fail(sc, t.line, "the kernel %s is defined "
			    "twice", (*entry)->name));
	/* The entry owns its parameter array from the first parameter on:
	 * count it now so that cuda_ptx_free frees it. */
	info->nentries++;
	return (0);
}

static int
scan_entry(scan *sc)
{
	cuda_ptx_entry *entry;
	token t;

	if (new_entry(sc, &entry) != 0)
		return (-1);
	if (next_token(sc, &t) != 0)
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
		return (fail(sc, t.line, "the kernel %s has no body",
		    entry->name));
	if (t.punct != '{')
		return (fail(sc, t.line, "'{' is expected to open the body of "
		    "%s", entry->name));
	return (scan_body(sc, entry, t.line));
}

/* The declaration of a reference ends where read_decl stopped. */
static int
skip_to_end(scan *sc, const token *endt)
{
	if (endt->punct == ';' || endt->punct == -1)
		return (0);
	return (fail(sc, endt->line, "';' is expected"));
}

static int
scan_global(scan *sc, int is_extern)
{
	decl d;
	token endt;
	cuda_ptx_global *grown, *g;
	unsigned i;

	if (read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (is_extern || d.extern_ || d.unsized)
		return (skip_to_end(sc, &endt));
	if (d.initialized)
		return (fail(sc, endt.line, "the global %s has an initializer: "
		    "initialized globals are not supported yet", d.name));
	if (endt.punct != ';')
		return (fail(sc, endt.line, "';' is expected after the global "
		    "%s", d.name));
	for (i = 0; i < sc->info->nglobals; i++)
		if (strcmp(sc->info->globals[i].name, d.name) == 0)
			return (fail(sc, endt.line, "the global %s is defined "
			    "twice", d.name));
	grown = grow(sc->info->globals, sc->info->nglobals, sizeof(*grown),
	    CUDA_PTX_MAX_GLOBALS);
	if (grown == NULL)
		return (fail(sc, endt.line, "the module holds more than %d "
		    "globals", CUDA_PTX_MAX_GLOBALS));
	sc->info->globals = grown;
	g = &grown[sc->info->nglobals++];
	memset(g, 0, sizeof(*g));
	memcpy(g->name, d.name, sizeof(d.name));
	g->size = (size_t)d.elem * d.count;
	return (0);
}

/* Skip a device function: to the end of its body or of its prototype. */
static int
skip_func(scan *sc)
{
	unsigned depth = 0;
	token t;

	for (;;) {
		if (next_token(sc, &t) != 0)
			return (-1);
		if (t.punct == -1)
			return (fail(sc, t.line, "a function is not closed"));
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
skip_statement(scan *sc)
{
	token t;

	do {
		if (next_token(sc, &t) != 0)
			return (-1);
	} while (t.punct != ';' && t.punct != -1);
	return (0);
}

/* ---- the directives of the module scope ---------------------------------- */

static int
dir_version(scan *sc, module_state *st)
{
	token t;

	if (next_token(sc, &t) != 0)
		return (-1);
	if (t.punct != 0 || !isdigit((unsigned char)t.s[0]))
		return (fail(sc, t.line, "the .version has no value"));
	st->have_version = 1;
	return (0);
}

static int
dir_target(scan *sc, module_state *st)
{
	token t, n;
	const char *save;
	unsigned line;

	if (next_token(sc, &t) != 0)
		return (-1);
	if (t.punct != 0)
		return (fail(sc, t.line, "the .target names no architecture"));
	for (;;) {
		save = sc->p;
		line = sc->line;
		if (next_token(sc, &n) != 0)
			return (-1);
		if (n.punct != ',') {
			sc->p = save;
			sc->line = line;
			break;
		}
		if (next_token(sc, &n) != 0)
			return (-1);
	}
	st->have_target = 1;
	return (0);
}

static int
dir_address_size(scan *sc, module_state *st)
{
	unsigned long v;
	token t;

	(void)st;
	if (next_token(sc, &t) != 0)
		return (-1);
	if (parse_uint(&t, &v) != 0 || (v != PTX_ADDR_BITS_32 && v != PTX_ADDR_BITS_64))
		return (fail(sc, t.line, "the address size is not 32 or 64"));
	if (v != PTX_ADDR_BITS_64)
		return (fail(sc, t.line, "only 64-bit PTX is supported"));
	return (0);
}

static int
dir_entry(scan *sc, module_state *st)
{
	(void)st;
	return (scan_entry(sc));
}

static int
dir_func(scan *sc, module_state *st)
{
	(void)st;
	return (skip_func(sc));
}

static int
dir_global(scan *sc, module_state *st)
{
	return (scan_global(sc, st->is_extern));
}

/* .file has no ';': it ends with its line. */
static int
dir_file(scan *sc, module_state *st)
{
	(void)st;
	while (sc->p < sc->end && *sc->p != '\n')
		sc->p++;
	return (0);
}

/* A module-scope .shared counts toward every kernel. */
static int
dir_shared(scan *sc, module_state *st)
{
	decl d;
	token endt;

	(void)st;
	if (read_decl(sc, &d, &endt) != 0)
		return (-1);
	if (d.unsized || d.extern_)
		return (0);
	if (d.align == 0)
		d.align = d.elem;
	sc->module_shared = (uint64_t)align_up((unsigned)sc->module_shared,
	    d.align) + (uint64_t)d.elem * d.count;
	if (sc->module_shared > SHARED_TOTAL_MAX)
		return (fail(sc, endt.line, "the shared memory of the module "
		    "is too large"));
	return (0);
}

static int
dir_pragma(scan *sc, module_state *st)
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
	int (*handler)(scan *, module_state *);
} directives[] = {
	{ ".version", dir_version }, { ".target", dir_target },
	{ ".address_size", dir_address_size }, { ".entry", dir_entry },
	{ ".func", dir_func }, { ".global", dir_global },
	{ ".const", dir_global }, { ".pragma", dir_pragma },
	{ ".file", dir_file }, { ".shared", dir_shared },
	{ ".section", dir_func }
};

/* One directive of the module scope: 0 handled, -1 error. */
static int
module_directive(scan *sc, const token *t, module_state *st)
{
	size_t i;

	if (is(t, ".visible") || is(t, ".weak"))
		return (0);	/* linkage: the directive after it says what */
	if (is(t, ".extern")) {
		st->is_extern = 1;
		return (0);
	}
	if (is_any(t, skipped_module))
		return (skip_statement(sc));
	for (i = 0; i < sizeof(directives) / sizeof(directives[0]); i++)
		if (is(t, directives[i].name)) {
			int rc = directives[i].handler(sc, st);

			st->is_extern = 0;
			return (rc);
		}
	return (fail(sc, t->line, "unexpected '%.*s' at module scope",
	    (int)t->n, t->s));
}

/* The module-scope shared memory is part of every kernel's. */
static int
add_module_shared(scan *sc)
{
	unsigned i;
	uint64_t total;

	for (i = 0; i < sc->info->nentries; i++) {
		total = sc->info->entries[i].static_shared + sc->module_shared;
		if (total > SHARED_TOTAL_MAX)
			return (fail(sc, 1, "the shared memory of the kernel "
			    "%s is too large", sc->info->entries[i].name));
		sc->info->entries[i].static_shared = (unsigned)total;
	}
	return (0);
}

/* Drop what a failed scan built and keep the message. */
static int
scan_failed(cuda_ptx_info *info)
{
	char error[sizeof(info->error)];
	unsigned line = info->line;

	memcpy(error, info->error, sizeof(error));
	cuda_ptx_free(info);
	memcpy(info->error, error, sizeof(error));
	info->line = line;
	return (-1);
}

int
cuda_ptx_scan(const char *text, size_t len, cuda_ptx_info *info)
{
	module_state st = { 0, 0, 0 };
	scan sc;
	token t;

	memset(info, 0, sizeof(*info));
	sc.p = text;
	sc.end = text + len;
	sc.line = 1;
	sc.info = info;
	sc.module_shared = 0;
	if (text == NULL) {
		fail(&sc, 1, "there is no text");
		return (-1);
	}
	for (;;) {
		if (next_token(&sc, &t) != 0)
			return (scan_failed(info));
		if (t.punct == -1)
			break;
		if (module_directive(&sc, &t, &st) != 0)
			return (scan_failed(info));
	}
	if (add_module_shared(&sc) != 0)
		return (scan_failed(info));
	if (!st.have_version)
		fail(&sc, 1, "the module has no .version");
	else if (!st.have_target)
		fail(&sc, 1, "the module has no .target");
	else
		return (0);
	return (scan_failed(info));
}

void
cuda_ptx_free(cuda_ptx_info *info)
{
	unsigned i;

	for (i = 0; i < info->nentries; i++)
		free(info->entries[i].params);
	free(info->entries);
	free(info->globals);
	info->entries = NULL;
	info->globals = NULL;
	info->nentries = 0;
	info->nglobals = 0;
}
