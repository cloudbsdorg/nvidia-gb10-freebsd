/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _NVIDIA_CONSOLE_TEST_H_
#define _NVIDIA_CONSOLE_TEST_H_
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nvidia_console_lost.h"
#include "nvidia_console_policy.h"
#include "vt_share_core.h"

#define CHECK(condition, message) do {					\
	if (!(condition)) {						\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, message); \
		failures++;						\
	}								\
} while (0)

/* Shared between the files of this module. */
extern unsigned int failures;
void group_ok(unsigned int before, const char *name);

/*
 * The unload gate fake: the unload can run at the instant a submission takes
 * the lock (close_at_lock), so a submission that loses the race is refused.
 * The work the gate takes is queued; a drain runs it (nct_gate_drain).
 */
#define NCT_GATE_WORK_MAX	32
struct nct_gate_fake {
	struct vsc_gate gate;
	int close_at_lock;	/* the unload closes the gate at the lock */
	int held;
	int queued;
	int drained;
	int queued_after_drain;
	int enqueued_unlocked;
	void	(*run)(void *work);	/* the queued work runs */
	void	*work[NCT_GATE_WORK_MAX];	/* the work the gate took */
	int nwork;		/* the work that is waiting for a drain */
};
extern struct nct_gate_fake nct_gate;
void nct_gate_reset(void);
void nct_gate_queue(void *work);
void nct_gate_drain(void);

void test_parse_enable(void);
void test_parse_mode(void);
void test_choose_mode(void);
void test_assign_heads(void);
void test_connector_name(void);
void test_pitch(void);
void test_version_macros(void);
void test_rescan_policy(void);
void test_slots(void);
void test_replay_after_refusal(void);
void test_lost_work(void);
void test_gate(void);
void test_gate_refusals(void);
void test_gate_threads(void);

#endif
