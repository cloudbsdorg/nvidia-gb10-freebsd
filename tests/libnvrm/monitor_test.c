/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_test.c - tests of the monitor: the core API, the fake provider
 * (the provider the registry holds for the tests) and the JSON output of
 * the monitor.  Every group has a control: a case that must fail, or an
 * expected-unavailable value, so a test that cannot fail is visible.
 */
#include <sys/types.h>
#include <sys/capsicum.h>
#include <sys/wait.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include "t.h"
#include "monitor_check.h"

#include "fault_calloc.h"

#include "monitor_test/monitor_test_engine_cases.h"

#include "monitor_test/monitor_test_process_cases.h"

#include "monitor_test/monitor_test_json_cases.h"

