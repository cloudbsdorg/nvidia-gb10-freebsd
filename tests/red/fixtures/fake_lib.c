/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_lib.c - a small library for the tests of the red set engine: one
 * function that does it right (a stored value that is read back), one that
 * does it wrong (it reports success and reads back nothing) and one that
 * answers not-supported.
 */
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

/* many arguments: the first eleven numbers after the output are summed */
/* #lizard forgives -- this function exists to be called with twelve arguments: the engine's call of a wide entry point is what the fixture shows */
int
fakeSum12(long *out, long a, long b, long c, long d, long e, long f, long g,
    long h, long i, long j, long k)
{
	*out = a + b + c + d + e + f + g + h + i + j + k;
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
