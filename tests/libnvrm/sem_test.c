/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test.c - the semaphore pool of a device: the slots, the CPU wait on
 * the OS event, the wait-any, the CPU signal with its wake, the device loss
 * and the external semaphore descriptor.
 */
#include <sys/types.h>

#include <sys/event.h>
#include <sys/resource.h>

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_event.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_internal.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#include "sem_test/sem_test_pool_cases.h"

#include "sem_test/sem_test_pool_cases_2.h"

#include "sem_test/sem_test_wait_cases.h"

#include "sem_test/sem_test_wait_cases_2.h"

#include "sem_test/sem_test_fork_cases.h"

