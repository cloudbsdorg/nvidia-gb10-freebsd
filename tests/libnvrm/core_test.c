/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test.c - tests of the libnvrm core and the fake backend: registry,
 * enumeration and its failure paths, the layered device model (identity,
 * gpu class, family, board decorators), the JSON emitter and schema
 * generator, names, the Capsicum helper.  Built with the library sources and
 * coverage; the gate demands 100% line and branch coverage of the core and
 * the fake backend.  Every group has a control: a case that must fail, or an
 * expected-unavailable value, so a test that cannot fail is visible.
 */
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/wait.h>

#include <signal.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include "nvrm_rm_sys.h"
#include "t.h"
#include "t_version.h"

#include "fault_calloc.h"

#include "core_test/core_test_registry_cases.h"

#include "core_test/core_test_device_cases.h"

#include "core_test/core_test_model_cases.h"

#include "core_test/core_test_chipset_cases.h"

#include "core_test/core_test_field_cases.h"

#include "core_test/core_test_fake_cases.h"

#include "core_test/core_test_page_cases.h"

#include "core_test/core_test_gap_cases.h"

#include "core_test/core_test_json_cases.h"

