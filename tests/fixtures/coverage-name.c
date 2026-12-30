/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * coverage-name.c - the fixture of the coverage inventory's checker: a file
 * that holds a name only in a comment, a name only in an assertion, a name
 * that is a definition, a definition whose body names nothing, a definition
 * whose body names the symbol only in a string, a definition whose call is
 * in a block that is never compiled, and a definition whose brace is on the
 * line of its parameter list.  The suite of the inventory plants rows that
 * name each of them, to prove that the checker takes a definition and
 * nothing else.
 *
 * This file is never compiled: it is a fixture, and it is not a test.
 */

/* comment_only_name is the name of a test that this file does not hold. */

static_assert(1, "assert_only_name is the name of an assertion, not of a test.");

static void
real_test_name(void)
{
	cuFixtureSymbol(0);
}

static void
empty_body_name(void)
{
}

static void
string_body_name(void)
{
	const char *message = "cuFixtureSymbol";
}

static void
inactive_body_name(void)
{
#if 0
	cuFixtureSymbol(0);
#endif
}

static void
elif_dead_body_name(void)
{
#if 0
#elif 0
	cuFixtureSymbol(0);
#endif
}

static void
elif_live_body_name(void)
{
#if 0
#elif 1
	cuFixtureSymbol(0);
#endif
}

static void
elif_taken_body_name(void)
{
#if 1
#elif 1
	cuFixtureSymbol(0);
#endif
}

static void
hex_dead_body_name(void)
{
#if 0x0
	cuFixtureSymbol(0);
#endif
}

static void
octal_dead_body_name(void)
{
#if 00
	cuFixtureSymbol(0);
#endif
}

static void
line_comment_dead_body_name(void)
{
#if 0 // the old body
	cuFixtureSymbol(0);
#endif
}

static void
block_comment_dead_body_name(void)
{
#if 0 /* the old body */
	cuFixtureSymbol(0);
#endif
}

static void
comment_inside_dead_body_name(void)
{
#if /* never */ 0
	cuFixtureSymbol(0);
#endif
}

static void
line_comment_live_body_name(void)
{
#if 1 // the live body
	cuFixtureSymbol(0);
#endif
}

static void
paren_dead_body_name(void)
{
#if (0)
	cuFixtureSymbol(0);
#endif
}

static void
same_line_brace(int a) {
	cuFixtureSymbol(a);
}

static void
empty_body_then_global(void)
{
}

static const char *global_table[] = { "x", cuFixtureSymbol };

/* A column-zero control statement exercises the C keyword check. */
while (0) {
	cuFixtureSymbol(0);
}

/* Give the macro end an identifier that the C keyword check accepts. */
#define COVERAGE_END(value) while (value)
#define COVERAGE_NAME_MACRO(text) do {				\
	(void)(text);						\
} COVERAGE_END(0)

static void
unmatched_paren(void
{
}
