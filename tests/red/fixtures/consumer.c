/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * consumer.c - a library that needs another one that sits beside it, as
 * libcudart needs libcuda: the red set has to find the second without help
 * from the environment.
 */
extern int fakeGet(long *out);

int
consumerGet(long *out)
{
	return (fakeGet(out));
}
