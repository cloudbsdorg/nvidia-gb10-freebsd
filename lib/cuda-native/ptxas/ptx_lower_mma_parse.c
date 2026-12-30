/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptx_lower_mma_parse.c - the syntax of the mma instruction: its shape,
 * kind, element types and operands, and the check that the form is one the
 * lowering of ptx_lower_mma.c takes.
 */
#include <ctype.h>
#include <stdbool.h>
#include <string.h>

#include "ptx_lower.h"
#include "ptx_lower_mma.h"

/* Small float formats: exponent and mantissa bits, bias, sign and the
 * first magnitude code that is infinity or NaN (0: every code is finite). */
const struct small_float mma_formats[ELEMENTS] = {
	[BF16] = { "bf16", 0, 0, 0, false, 0 },
	[TF32] = { "tf32", 0, 0, 0, false, 0 },
	[E4M3] = { "e4m3", 4, 3, 7, true, 0x7f },
	[E5M2] = { "e5m2", 5, 2, 15, true, 0x7c },
	[E3M2] = { "e3m2", 3, 2, 3, true, 0 },
	[E2M3] = { "e2m3", 2, 3, 1, true, 0 },
	[E2M1] = { "e2m1", 2, 1, 1, true, 0 },
	[UE8M0] = { "ue8m0", 0, 0, 0, false, 0 },
	[UE4M3] = { "ue4m3", 4, 3, 7, false, 0x7f },
};

const char *
mma_blank(const char *p, const char *end)
{
	while (p < end && isspace((unsigned char)*p))
		p++;
	return (p);
}

const char *
mma_expect(const char *p, const char *end, char ch)
{
	if (p == NULL)
		return (NULL);
	p = mma_blank(p, end);
	return (p < end && *p == ch ? p + 1 : NULL);
}

/* A plain register that is not one of the scoped temporaries. */
const char *
mma_reg(const char *p, const char *end, char *name)
{
	static const char reserved[] = "%__cn_";
	const char *start;
	size_t n;

	if (p == NULL)
		return (NULL);
	p = start = mma_blank(p, end);
	if (p == end || *p++ != '%')
		return (NULL);
	while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '$'))
		p++;
	n = p - start;
	if (n <= 1 || n >= OPERAND_SIZE ||
	    (n >= sizeof(reserved) - 1 && !memcmp(start, reserved, sizeof(reserved) - 1)))
		return (NULL);
	memcpy(name, start, n);
	name[n] = 0;
	return (p);
}

const char *
mma_vector(const char *p, const char *end, char (*names)[OPERAND_SIZE], unsigned n)
{
	unsigned i;

	p = mma_expect(p, end, '{');
	for (i = 0; i < n && p != NULL; i++) {
		p = mma_reg(p, end, names[i]);
		p = mma_expect(p, end, i + 1 == n ? '}' : ',');
	}
	return (p);
}

/* Two outputs in one register leave the product undefined. */
bool
mma_distinct(char (*names)[OPERAND_SIZE], unsigned n)
{
	unsigned i, j;

	/* Time: O(n^2) for the few accumulators.  Space: O(1). */
	for (i = 0; i < n; i++)
		for (j = i + 1; j < n; j++)
			if (!strcmp(names[i], names[j]))
				return (false);
	return (true);
}

static const char *
immediate(const char *p, const char *end, unsigned *value)
{
	if (p == NULL)
		return (NULL);
	p = mma_blank(p, end);
	if (p == end || !isdigit((unsigned char)*p) ||
	    (p + 1 < end && isalnum((unsigned char)p[1])))
		return (NULL);
	*value = (unsigned)(*p - '0');
	return (p + 1);
}

const char *
mma_selector(const char *p, const char *end, unsigned *byte, unsigned *thread)
{
	p = immediate(mma_expect(p, end, '{'), end, byte);
	p = immediate(mma_expect(p, end, ','), end, thread);
	return (mma_expect(p, end, '}'));
}

/* Consume one dot-separated qualifier when it is next. */
static bool
qualifier(const char **p, const char *end, const char *name)
{
	size_t n = strlen(name);

	if ((size_t)(end - *p) <= n || memcmp(*p, name, n) ||
	    ((*p)[n] != '.' && !isspace((unsigned char)(*p)[n])))
		return (false);
	*p += n + ((*p)[n] == '.');
	return (true);
}

static bool
element(const char **p, const char *end, enum element *e)
{
	unsigned i;

	for (i = 0; i < ELEMENTS; i++)
		if (qualifier(p, end, mma_formats[i].name)) {
			*e = i;
			return (true);
		}
	return (false);
}

static bool
f8f6f4(enum element e)
{
	return (e >= E4M3 && e <= E2M1);
}

/* PTX ISA Table 45: the scale vectors and scale types of each kind. */
static bool
kind_scales(enum kind kind, unsigned vec, enum element scale)
{
	switch (kind) {
	case MXF8F6F4:
		return (vec == 1 && scale == UE8M0);
	case MXF4:
		return (vec == 2 && scale == UE8M0);
	case MXF4NVF4:
		return ((vec == 2 && scale == UE8M0) ||
		    (vec == 4 && (scale == UE8M0 || scale == UE4M3)));
	default:
		return (false);
	}
}

/* PTX ISA Table 46: a byte-id is a multiple of the vector size. */
bool
mma_valid_scales(const struct mma *m, unsigned vec)
{
	return (kind_scales(m->kind, vec, m->scale) &&
	    m->byte_a % vec == 0 && m->byte_a < QUAD &&
	    m->byte_b % vec == 0 && m->byte_b < QUAD &&
	    m->thread_a < 2 && m->thread_b < QUAD);
}

static bool
shape(const char **p, const char *end, struct mma *m)
{
	static const char *const shapes[] = { "m16n8k4", "m16n8k8", "m16n8k16",
	    "m16n8k32", "m16n8k64" };
	static const unsigned k_of[] = { 4, 8, 16, 32, 64 };
	unsigned i;

	m->k = 0;
	for (i = 0; i < sizeof(shapes) / sizeof(shapes[0]) && m->k == 0; i++)
		if (qualifier(p, end, shapes[i]))
			m->k = k_of[i];
	return (m->k != 0 && qualifier(p, end, "row") && qualifier(p, end, "col"));
}

/* The optional .kind, .block_scale and .scale_vec qualifiers. */
static bool
kind(const char **p, const char *end, struct mma *m, unsigned *vec,
    bool *scaled)
{
	static const char *const kinds[] = { [F8F6F4] = "kind::f8f6f4",
	    [MXF8F6F4] = "kind::mxf8f6f4", [MXF4] = "kind::mxf4",
	    [MXF4NVF4] = "kind::mxf4nvf4" };
	static const char *const vectors[] = { [1] = "scale_vec::1X",
	    [2] = "scale_vec::2X", [4] = "scale_vec::4X" };
	unsigned i;

	m->kind = PLAIN;
	for (i = F8F6F4; i <= MXF4NVF4; i++)
		if (qualifier(p, end, kinds[i]))
			m->kind = i;
	*scaled = qualifier(p, end, "block_scale");
	/* mxf4 defaults to 2X and mxf8f6f4 to 1X; mxf4nvf4 names its own. */
	*vec = m->kind == MXF4 ? 2 : m->kind == MXF4NVF4 ? 0 : 1;
	for (i = 1; *scaled && i < sizeof(vectors) / sizeof(vectors[0]); i++)
		if (vectors[i] != NULL && qualifier(p, end, vectors[i]))
			*vec = i;
	return (*vec != 0 && *scaled == (m->kind >= MXF8F6F4));
}

/* Parse the opcode after "mma.sync.aligned.". */
bool
mma_opcode(const char **p, const char *end, struct mma *m, unsigned *vec,
    bool *scaled)
{
	if (!shape(p, end, m) || !kind(p, end, m, vec, scaled))
		return (false);
	if (!qualifier(p, end, "f32") || !element(p, end, &m->a) ||
	    !element(p, end, &m->b) || !qualifier(p, end, "f32"))
		return (false);
	if (*scaled && !element(p, end, &m->scale))
		return (false);
	return (*p < end && isspace((unsigned char)**p));
}

static bool
fp8(enum element e)
{
	return (e == E4M3 || e == E5M2);
}

/* The container of a form without .kind: BF16, TF32 or FP8, or 0. */
static unsigned
plain_container(const struct mma *m)
{
	if (m->a == BF16 && m->b == BF16 && (m->k == 8 || m->k == 16))
		return (HALF_BITS);
	if (m->a == TF32 && m->b == TF32 && (m->k == 4 || m->k == 8))
		return (WORD_BITS);
	return (m->k == 32 && fp8(m->a) && fp8(m->b) ? BYTE_BITS : 0);
}

/* The element container in bits of a form this file takes, or 0. */
static unsigned
container(const struct mma *m)
{
	switch (m->kind) {
	case PLAIN:
		return (plain_container(m));
	case F8F6F4:
	case MXF8F6F4:
		return (m->k == 32 && f8f6f4(m->a) && f8f6f4(m->b) ? BYTE_BITS : 0);
	default:
		return (m->k == 64 && m->a == E2M1 && m->b == E2M1 ?
		    BYTE_BITS / 2 : 0);
	}
}

/* Shapes, element types and kinds of the PTX ISA mma syntax this file takes. */
bool
mma_form(struct mma *m)
{
	m->container = container(m);
	if (m->container == 0)
		return (false);
	/* A quad holds a column of B: k / 4 elements in each lane. */
	m->per = WORD_BITS / m->container;
	m->b_regs = m->k / QUAD / m->per;
	m->a_regs = 2 * m->b_regs;
	return (true);
}
