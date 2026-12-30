/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_lib.c - a small library for the tests of the red set engine: one
 * function that does it right (a stored value that is read back), one that
 * does it wrong (it reports success and reads back nothing) and one that
 * answers not-supported.
 */
#include <stdarg.h>

static long stored;

int
fakeSet(long value)
{
	stored = value;
	return (0);
}

int
fakeGet(long *out)
{
	*out = stored;
	return (0);
}

int
fakeWrongGet(long *out)
{
	(void)out;
	return (0);
}

int
fakeUnsupported(long *out)
{
	(void)out;
	return (801);
}

/* two functions that write different values: a contract that reads a
 * variable twice sees each in turn */
int
fakeFive(long *out)
{
	*out = 5;
	return (0);
}

int
fakeSeven(long *out)
{
	*out = 7;
	return (0);
}

/* the length of a string, written to out */
int
fakeStrLen(const char *text, long *out)
{
	long n = 0;

	while (text[n] != '\0')
		n++;
	*out = n;
	return (0);
}

/* many arguments (twelve in all, the callee reads them as a variable list): the
 * eleven numbers after the output are summed */
enum { SUM_REST = 10 };
int
fakeSum12(long *out, long first, ...)
{
	va_list rest;
	long sum = first;

	va_start(rest, first);
	for (int n = 0; n < SUM_REST; n++)
		sum += va_arg(rest, long);
	va_end(rest);
	*out = sum;
	return (0);
}

/* a function that calls back, as cuStreamAddCallback does */
int
fakeCallback(void (*callback)(void *, int, int *), int *counter)
{
	callback(0, 0, counter);
	return (0);
}

/* a function of which only refusals can be known: it answers an error */
int
fakeAlwaysNo(long value)
{
	(void)value;
	return (1);
}

/* writes 42 at the address it is given: a contract can hand it the middle of
 * a variable */
int
fakeAtOffset(long *out)
{
	*out = 42;
	return (0);
}
