/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * coverage-stream.c - the fixture of the coverage inventory's checker for the
 * rows whose note says that a stream other than the default one is refused:
 * a source that does refuse it.  The suite of the inventory plants a row
 * that names this file as its implementation, to prove that the checker
 * finds the refusal in the code.
 *
 * This file is never compiled: it is a fixture, and it is not a test.
 */

int
fixture_async(void *dst, void *stream)
{
	if (stream != NULL)
		return (cudaErrorNotSupported);
	return (0);
}
