/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef LIBCUDA_TEST_T_SHARED_H_
#define LIBCUDA_TEST_T_SHARED_H_

/* t_shared.h - the helper header of a test program that is built from more
 * than one translation unit.  It asks t.h for the shared counters and
 * declares the helpers the units share.  The program links t_counters.c,
 * which holds the counters themselves.
 *
 * Every unit of the program includes this header first; t.h is included
 * through it, so the macros of the helper are the same everywhere.
 */
#define T_SHARED_COUNTERS 1
#include "t.h"

#endif
