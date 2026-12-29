/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>

/* What strerror(3) leaves in errno, 0 to leave it alone: the C library may
 * change errno in any call that does not fail. */
static _Thread_local int strerror_leaves;

/* This program's strerror(3), which the transport's object file calls too. */
char *
strerror(int num)
{
	static _Thread_local char text[NL_TEXTMAX];

	(void)strerror_r(num, text, sizeof(text));
	if (strerror_leaves != 0)
		errno = strerror_leaves;
	return (text);
}
