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
