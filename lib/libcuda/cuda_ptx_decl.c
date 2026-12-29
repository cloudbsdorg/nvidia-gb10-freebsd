/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The declarations of the PTX scan: the type of a declaration, its
 * modifiers, its alignment and its array part.  A declaration is read by
 * the module scope (a global) and by a kernel (a parameter), and both need
 * the same reading.
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <string.h>
#include <xlocale.h>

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
			d->type = t;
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
	d->array = true;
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
	d->initialized = t.punct == '=';
	*end = t;
	return (0);
}

/* PTX ISA 4.5, integer bases and exact floating-point representations. */
#define PTX_BINARY_RADIX 2
#define PTX_HEX_RADIX 16
#define PTX_HEX_DIGITS_PER_BYTE 2
#define PTX_PREFIX_LENGTH 2
/* Bound scratch for one numeric token including exponent and suffix. */
#define PTX_LITERAL_CAPACITY 256

static int
integer_literal(char *text, uint64_t *bits)
{
	char *end;
	size_t length = strlen(text);
	int base = 0;

	if (length != 0 && text[length - 1] == 'U')
		text[length - 1] = '\0';
	if (strncmp(text, "0b", PTX_PREFIX_LENGTH) == 0 ||
	    strncmp(text, "0B", PTX_PREFIX_LENGTH) == 0) {
		text += PTX_PREFIX_LENGTH;
		base = PTX_BINARY_RADIX;
	}
	if (!isdigit((unsigned char)*text))
		return (-1);
	errno = 0;
	*bits = strtoull(text, &end, base);
	return (errno == 0 && *end == '\0' ? 0 : -1);
}

static int
float_literal(char *text, size_t width, uint64_t *bits)
{
	char *end;
	locale_t locale;
	double value;
	float narrow;
	size_t i;

	if (text[0] == '0' && strchr("fFdD", text[1]) != NULL &&
	    text[1] != '\0') {
		bool single = tolower((unsigned char)text[1]) == 'f';

		text += PTX_PREFIX_LENGTH;
		if (width != (single ? sizeof(float) : sizeof(double)) ||
		    strlen(text) != width * PTX_HEX_DIGITS_PER_BYTE)
			return (-1);
		for (i = 0; text[i] != '\0'; i++)
			if (!isxdigit((unsigned char)text[i]))
				return (-1);
		*bits = strtoull(text, NULL, PTX_HEX_RADIX);
		return (0);
	}
	if (strspn(text, "0123456789.eE+-") != strlen(text))
		return (-1);
	/* A process locale with a decimal comma must not consume the next
	 * element of the PTX list. */
	locale = newlocale(LC_NUMERIC_MASK, "C", NULL);
	if (locale == NULL)
		return (-1);
	value = strtod_l(text, &end, locale);
	freelocale(locale);
	if (end == text || *end != '\0')
		return (-1);
	if (width == sizeof(float)) {
		uint32_t word;

		narrow = (float)value;
		memcpy(&word, &narrow, sizeof(word));
		*bits = word;
	} else
		memcpy(bits, &value, sizeof(value));
	return (0);
}

static void
read_exponent(cuda_ptx_scan_state *sc, const cuda_ptx_token *t)
{
	/* The general lexer returns the sign of an exponent separately. */
	if (strchr("eE", t->s[t->n - 1]) != NULL &&
	    sc->p < sc->end && (*sc->p == '+' || *sc->p == '-')) {
		sc->p++;
		while (sc->p < sc->end && isdigit((unsigned char)*sc->p))
			sc->p++;
	}
}

static bool
integer_fits(const cuda_ptx_decl *d, uint64_t magnitude, bool negative)
{
	unsigned width = d->elem * CHAR_BIT;
	uint64_t sign = UINT64_C(1) << (width - 1);

	if (d->type.s[1] == 's' || negative)
		return (d->type.s[1] != 'u' && magnitude <= sign - !negative);
	return (magnitude <= (sign | (sign - 1)));
}

static int
literal(cuda_ptx_scan_state *sc, const cuda_ptx_decl *d, cuda_ptx_token *t,
    uint64_t *bits)
{
	char text[PTX_LITERAL_CAPACITY];
	bool negative = t->punct == '-';
	bool floating = cuda_ptx_is(&d->type, ".f32") ||
	    cuda_ptx_is(&d->type, ".f64");
	size_t length;

	if (negative || t->punct == '+')
		if (cuda_ptx_next_token(sc, t) != 0)
			return (-1);
	if (t->punct != 0 || t->n == 0)
		return (-1);
	if (floating)
		read_exponent(sc, t);
	length = (size_t)(sc->p - t->s);
	if (length >= sizeof(text))
		return (-1);
	memcpy(text, t->s, length);
	text[length] = '\0';
	if (floating) {
		if (float_literal(text, d->elem, bits) != 0)
			return (-1);
		if (negative)
			*bits ^= UINT64_C(1) << (d->elem * CHAR_BIT - 1);
	} else {
		if (d->type.s[1] == 'f' || cuda_ptx_is(&d->type, ".bf16") ||
		    cuda_ptx_is(&d->type, ".bf16x2") ||
		    integer_literal(text, bits) != 0 ||
		    !integer_fits(d, *bits, negative))
			return (-1);
		if (negative)
			*bits = -*bits;
	}
	return (0);
}

static int
append_value(cuda_ptx_global *g, size_t count, size_t *capacity, unsigned width,
    uint64_t bits)
{
	unsigned char *grown;
	unsigned i;

	if (count == *capacity) {
		*capacity = *capacity == 0 ? 1 : *capacity + *capacity;
		grown = reallocarray(g->initial, *capacity, width);
		if (grown == NULL)
			return (-1);
		g->initial = grown;
	}
	for (i = 0; i < width; i++) {
		g->initial[g->initial_bytes++] = (unsigned char)bits;
		bits >>= CHAR_BIT;
	}
	return (0);
}

/* PTX ISA 5.4.4. Grow only the explicit prefix, even for a large declared
 * extent. The scan owns the buffer from the first value onward. */
int
cuda_ptx_initializer(cuda_ptx_scan_state *sc, const cuda_ptx_decl *d,
    cuda_ptx_global *g)
{
	cuda_ptx_token t;
	uint64_t bits;
	size_t capacity = 0, count = 0;
	size_t limit = d->unsized ? CUDA_PTX_ARRAY_COUNT_MAX : d->count;

	if (cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (d->array) {
		if (t.punct != '{')
			goto bad;
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
	}
	for (;;) {
		if (count == limit || literal(sc, d, &t, &bits) != 0)
			goto bad;
		if (append_value(g, count, &capacity, d->elem, bits) != 0)
			return (cuda_ptx_fail(sc, t.line,
			    "out of memory for initializer"));
		count++;
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
		if (!d->array || t.punct == '}')
			break;
		if (t.punct != ',')
			goto bad;
		if (cuda_ptx_next_token(sc, &t) != 0)
			return (-1);
	}
	if (d->array && cuda_ptx_next_token(sc, &t) != 0)
		return (-1);
	if (t.punct != ';')
		goto bad;
	g->init_end = t.s - sc->start;
	if (d->unsized)
		g->size = g->initial_bytes;
	return (0);
bad:
	return (cuda_ptx_fail(sc, t.line, "invalid initializer for %s", d->name));
}
