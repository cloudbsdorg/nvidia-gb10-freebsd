/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef COHERENCE_STAND_IN_H
#define COHERENCE_STAND_IN_H

#include <stdatomic.h>

enum {
	STAND_IN_BYTES = 4096,
	FAIL_NONE = 0
};

/* What the stand-in holds: made less let go. */
extern _Atomic int made_contexts, made_modules, made_hosts, made_allocs;
/* The number of the driver call that fails (FAIL_NONE for none), and the calls counted so far. */
extern int stand_in_fail_at, stand_in_calls;

#endif
