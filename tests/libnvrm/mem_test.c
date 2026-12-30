/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test.c - the libnvrm VA allocator, the memory
 * attribute rule, and the memory core on the fake backend's software GPU.
 * Built with the library sources and coverage; the gate demands 100% line
 * and branch coverage of nvrm_va.c, the nvrm_mem_*.c files and the nvrm_fake_mem_*.c files.
 * No hardware and no driver: everything runs on the fake memory model.
 *
 * Coverage includes read-back of VRAM and system memory through
 * both the CPU and the GPU model, a sparse map, and a 100k allocate/free loop
 * that leaves nothing behind (client counters and the backend's own).
 */
#include <sys/types.h>
#include <sys/capsicum.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include "t.h"

#include "fault_calloc.h"

#include "mem_test/mem_test_va_cases.h"

#include "mem_test/mem_test_client_cases.h"

#include "mem_test/mem_test_reserve_cases.h"

#include "mem_test/mem_test_map_cases.h"

#include "mem_test/mem_test_device_cases.h"

#include "mem_test/mem_test_fake_cases.h"

#include "mem_test/mem_test_default_cases.h"

#include "mem_test/mem_test_orphan_cases.h"

#include "mem_test/mem_test_errmsg_cases.h"

#include "mem_test/mem_test_unmap_cases.h"

#include "mem_test/mem_test_large_cases.h"

#include "mem_test/mem_test_gap_cases.h"

#include "mem_test/mem_test_extended_cases.h"

