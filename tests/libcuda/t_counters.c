/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* t_counters.c - the counters of a test program that is built from more
 * than one translation unit.  The program includes t_shared.h (which asks
 * for the shared form of the counters) and links this file, so that every
 * unit counts into the same total.
 */
int t_checks;
int t_fails;
