/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test.c - channel core and fake GPFIFO: ring capacity, the ordered
 * submit queue, semaphore methods, copies, faults, lifetime and concurrency.
 */
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/wait.h>

#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_chan.h>

#include "nvtypes.h"
#include "class/cl906f.h"
#include "class/clc86f.h"
#include "nvmisc.h"

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#include "chan_test/chan_test_support.h"
#include "chan_test/chan_test_support_counting.h"
#include "chan_test/chan_test_support_release.h"
#include "chan_test/chan_test_support_chan.h"

#include "chan_test/chan_test_create_cases.h"

#include "chan_test/chan_test_incomplete_cases.h"

#include "chan_test/chan_test_semaphores_cases.h"

#include "chan_test/chan_test_create_cases_2.h"

#include "chan_test/chan_test_queue_cases.h"

#include "chan_test/chan_test_load_cases.h"

#include "chan_test/chan_test_golden_cases.h"

#include "chan_test/chan_test_ring_cases.h"

#include "chan_test/chan_test_quiesce_cases.h"

#include "chan_test/chan_test_stall_cases.h"

#include "chan_test/chan_test_profile_cases.h"

#include "chan_test/chan_test_remap_cases.h"

#include "chan_test/chan_test_gap_cases.h"

#include "chan_test/chan_test_event_cases.h"

#include "chan_test/chan_test_errmsg_cases.h"

