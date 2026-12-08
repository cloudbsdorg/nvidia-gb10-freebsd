/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_internal.h - what the units of the robust test share: the
 * data every unit reads, the calls more than one unit makes, and the
 * constants of the run.
 *
 * The program is one program in several translation units, one per
 * concern, linked into one binary: every unit counts its checks into the
 * same counters, so every unit includes t_shared.h instead of t.h and the
 * program links t_counters.c.
 */
#ifndef LIBCUDA_TEST_ROBUST_TEST_INTERNAL_H_
#define LIBCUDA_TEST_ROBUST_TEST_INTERNAL_H_

#include <cuda.h>

/* The threads of a launch run, and the launches of one thread. */
#define NTHREADS	4
#define LAUNCHES	200		/* per thread */

/* The rounds of a racing test. */
#define RACE_ROUNDS	1500

/* The calls a thread makes while it is held in flight. */
enum {
	HELD_DTOH, HELD_HTOD, HELD_FREE, HELD_FREEHOST, HELD_RELEASE,
	HELD_RETAIN
};

/* t.h's t_done is a static function: every unit of this program has its
 * own copy of it, and a copy that no code of the unit calls is a warning
 * the build must not have.  The unit that owns main() prints the summary
 * of the run with it; the other units make this one reference instead. */
#define ROBUST_TEST_T_DONE_IS_USED()	((void)&t_done)

/* The kernel the fake backend loads, and the answer of the compiler of
 * the nvrm half. */
extern const char kernel_ptx[];
extern const char nv_answer[];

/* A context of the fake backend, made current. */
CUcontext make_context(void);

/* What the process holds: the resources a run leaves behind. */
void leak_check(const char *what, void (*cycle)(void),
    unsigned (*held)(void));
void leak_counters_work(void);

/* The misuse of the handles of the fake backend. */
void fake_bad_handles(void);
void fake_double_free(void);
void fake_use_after_destroy(void);
void fake_cross_context(void);

/* The launches of several threads on the fake backend. */
void fake_threads(void);
void fake_threads_contexts(void);

/* The cycles that must leave nothing behind. */
void fake_cycle(void);
void fake_cycle_abandoned(void);

/* The review findings: all of them, or the one that is named. */
extern unsigned review_ran;
void fake_review_findings(const char *only);
void fake_image_bounds(void);
void fake_free_race(unsigned rounds);
void fake_copy_free_race(unsigned rounds);
void fake_free_race_cycle(void);
void fake_copy_free_race_cycle(void);
void fake_primary_race(unsigned rounds);
void fake_primary_race_cycle(void);
void fake_primary_zero_references(void);
void fake_free_waits(int op, int copy_what, int free_what);
void fake_teardown_waits_for_free(void);
void fake_cancel_while_waiting(void);
void fake_cancel_inside_call(void);
void fake_cancel_retain_waiting(void);

/* The nvrm half. */
int test_nvrm(void);

#endif
