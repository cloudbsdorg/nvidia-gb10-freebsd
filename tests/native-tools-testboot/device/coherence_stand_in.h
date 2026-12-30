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

/* The name the stand-in gives every error: the exercises print it after the call that failed. */
#define STAND_IN_ERROR "CUDA_ERROR"

/* What the stand-in holds: made less let go (never below zero: a release of what was not made is counted in stand_in_bad_releases). */
extern _Atomic int made_contexts, made_modules, made_hosts, made_allocs;
extern _Atomic int stand_in_bad_releases;
/* The number of the driver call that fails (FAIL_NONE for none), the calls counted so far, and the name of the call that failed. */
extern int stand_in_fail_at, stand_in_calls;
extern const char *stand_in_failed_call;
/* How many launches played a kernel of the exercises, by name (count, exchange): a run that never reached its kernel proves nothing. */
extern _Atomic int stand_in_played_count, stand_in_played_exchange;

#endif
