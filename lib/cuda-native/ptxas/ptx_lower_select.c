/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <ctype.h>
#include <inttypes.h>
#include <string.h>

#include "ptx_lower.h"

/* PTX ISA 9.7.6. Integer true is all ones, floating true is 1.0. */
#define FLOAT_ONE_BITS UINT32_C(0x3f800000)
enum { SIGN_BIT = 31 }; /* High bit of a PTX word. */
static const char *const comparisons[] = { "eq", "ne", "lt", "le", "gt", "ge" };

static bool
token(const char **p, const char *end, const char *word)
{
	size_t n = strlen(word);

	if ((size_t)(end - *p) < n || memcmp(*p, word, n))
		return (false);
	*p += n;
	return (true);
}

/* For equal signs, subtraction cannot overflow a signed comparison.
 * For differing signs take the sign of a (signed) or b (unsigned). */
static void
emit_compare(FILE *out, const char *cmp, bool signed_input, uint32_t truth,
    const char *dst, const char *a, const char *b)
{
	bool equality = !strcmp(cmp, "eq") || !strcmp(cmp, "ne");
	bool reverse = !strcmp(cmp, "gt") || !strcmp(cmp, "le");
	bool invert = !strcmp(cmp, "eq") || !strcmp(cmp, "ge") || !strcmp(cmp, "le");
	const char *x = reverse ? b : a, *y = reverse ? a : b;

	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y; .reg .b32 %%__cn_t;"
	    "sub.u32 %%__cn_x,%s,%s;", x, y);
	if (equality)
		fputs("sub.u32 %__cn_y,0,%__cn_x; or.b32 %__cn_x,%__cn_x,%__cn_y;", out);
	else
		fprintf(out, "xor.b32 %%__cn_y,%s,%s; xor.b32 %%__cn_t,%%__cn_x,%s;"
		    "and.b32 %%__cn_t,%%__cn_t,%%__cn_y; xor.b32 %%__cn_x,%%__cn_x,%%__cn_t;",
		    x, y, signed_input ? x : y);
	fprintf(out, "shr.s32 %%__cn_x,%%__cn_x,%u;", SIGN_BIT);
	if (invert)
		fputs("not.b32 %__cn_x,%__cn_x;", out);
	fprintf(out, "and.b32 %s,%%__cn_x,0x%" PRIx32 "; }", dst, truth);
}

static const char *
compare(FILE *out, const char *p, const char *end)
{
	char dst[REGISTER_SIZE], a[REGISTER_SIZE], b[REGISTER_SIZE];
	const char *cmp = NULL, *type;
	uint32_t truth = UINT32_MAX;

	for (size_t i = 0; i < sizeof(comparisons) / sizeof(comparisons[0]); i++)
		if (token(&p, end, comparisons[i])) {
			cmp = comparisons[i];
			break;
		}
	if (!cmp)
		return (NULL);
	if (token(&p, end, ".f32."))
		truth = FLOAT_ONE_BITS;
	else if (!token(&p, end, ".s32.") && !token(&p, end, ".u32."))
		return (NULL);
	if (token(&p, end, "s32"))
		type = "s32";
	else if (token(&p, end, "u32"))
		type = "u32";
	else
		return (NULL);
	if (p == end || !isspace((unsigned char)*p))
		return (NULL);
	p = ptx_register(p, end, dst, ',');
	p = ptx_register(p, end, a, ',');
	p = ptx_register(p, end, b, ';');
	if (p)
		emit_compare(out, cmp, *type == 's', truth, dst, a, b);
	return (p);
}

const char *
ptx_selection(FILE *out, const char *p, const char *end)
{
	char dst[REGISTER_SIZE], a[REGISTER_SIZE], b[REGISTER_SIZE], sign[REGISTER_SIZE];

	if (token(&p, end, "set."))
		return (compare(out, p, end));
	if (!token(&p, end, "slct.") || p == end || !strchr("busf", *p) || !*p)
		return (NULL);
	p++;
	if (!token(&p, end, "32.s32") || p == end || !isspace((unsigned char)*p))
		return (NULL);
	p = ptx_register(p, end, dst, ',');
	p = ptx_register(p, end, a, ',');
	p = ptx_register(p, end, b, ',');
	p = ptx_register(p, end, sign, ';');
	if (p)
		fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y;"
		    "shr.s32 %%__cn_x,%s,%u; xor.b32 %%__cn_y,%s,%s;"
		    "and.b32 %%__cn_x,%%__cn_x,%%__cn_y; xor.b32 %s,%s,%%__cn_x; }",
		    sign, SIGN_BIT, a, b, dst, a);
	return (p);
}

/* PTX testp. Removing the sign orders IEEE encodings by magnitude,
 * followed by infinity and then all NaN payloads. */
struct magnitude {
	unsigned width;
	uint64_t mask, normal, infinity;
};
static const struct magnitude binary32 = {
	.width = 32, .mask = UINT32_C(0x7fffffff),
	.normal = UINT32_C(0x00800000), .infinity = UINT32_C(0x7f800000)
};
static const struct magnitude binary64 = {
	.width = 64, .mask = UINT64_C(0x7fffffffffffffff),
	.normal = UINT64_C(0x0010000000000000), .infinity = UINT64_C(0x7ff0000000000000)
};

enum category { FINITE_VALUE, INFINITY_VALUE, NUMBER, NAN_VALUE, NORMAL, SUBNORMAL };
static const struct classification {
	const char *name;
	enum category category;
} classes[] = {
	{ .name = "finite.", .category = FINITE_VALUE },
	{ .name = "infinite.", .category = INFINITY_VALUE },
	{ .name = "number.", .category = NUMBER },
	{ .name = "notanumber.", .category = NAN_VALUE },
	{ .name = "normal.", .category = NORMAL },
	{ .name = "subnormal.", .category = SUBNORMAL }
};

static void
classify(FILE *out, const struct magnitude *m, enum category category,
    const char *dst, const char *src)
{
	uint64_t lower = 0, limit = m->infinity;
	const char *cmp = "lt";

	switch (category) {
	case FINITE_VALUE: break;
	case INFINITY_VALUE: cmp = "eq"; break;
	case NUMBER: limit++; break;
	case NAN_VALUE: cmp = "gt"; break;
	case NORMAL: lower = m->normal; break;
	case SUBNORMAL: lower = 1; limit = m->normal; break;
	}
	fprintf(out, "{ .reg .b%u %%__cn_x; and.b%u %%__cn_x,%s,0x%" PRIx64 ";",
	    m->width, m->width, src, m->mask);
	/* Unsigned subtraction folds [lower,limit) into one comparison. */
	if (lower)
		fprintf(out, "sub.u%u %%__cn_x,%%__cn_x,0x%" PRIx64 ";", m->width, lower);
	fprintf(out, "setp.%s.u%u %s,%%__cn_x,0x%" PRIx64 "; }",
	    cmp, m->width, dst, limit - lower);
}

const char *
ptx_classify(FILE *out, const char *p, const char *end)
{
	const struct magnitude *m;
	char dst[REGISTER_SIZE], src[REGISTER_SIZE];
	size_t i, count = sizeof(classes) / sizeof(classes[0]);

	for (i = 0; i < count; i++)
		if (token(&p, end, classes[i].name))
			break;
	if (i == count)
		return (NULL);
	if (token(&p, end, "f32"))
		m = &binary32;
	else if (token(&p, end, "f64"))
		m = &binary64;
	else
		return (NULL);
	if (p == end || !isspace((unsigned char)*p))
		return (NULL);
	p = ptx_register(p, end, dst, ',');
	p = ptx_register(p, end, src, ';');
	if (p)
		classify(out, m, classes[i].category, dst, src);
	return (p);
}
