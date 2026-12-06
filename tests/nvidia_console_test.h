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
void test_gate(void);
void test_gate_refusals(void);
void test_gate_threads(void);

#endif
