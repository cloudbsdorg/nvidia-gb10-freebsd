/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

unsigned int failures;

void
group_ok(unsigned int before, const char *name)
{

	if (failures == before)
		printf("ok   %s\n", name);
}
