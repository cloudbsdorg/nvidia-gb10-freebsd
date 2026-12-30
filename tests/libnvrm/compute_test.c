/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test.c - compute launches: the QMD (against the QMD
 * NAK writes for the same kernel), the validation of a kernel (every refusal
 * of it, with the field named), the compute context and its failures, a
 * launch through the fake GPU that runs the probe's kernel, and the fake
 * compute engine's own refusals (a QMD or a launch the hardware would not
 * take kills the channel and nothing else).
 */
#include <sys/types.h>
#include <sys/mman.h>

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_compute.h>

#include "nvrm_cs.h"
#include "nvrm_fake.h"
#include "nvrm_internal.h"
#include "nvrm_methods.h"
#include "nvrm_compute_priv.h"
#include "chips/shared/nvrm_qmd.h"
#include "lk_params.h"
#include "t.h"
#include "fault_calloc.h"

#include "compute_test/compute_test_qmd_cases.h"

#include "compute_test/compute_test_qmd_cases_2.h"

#include "compute_test/compute_test_open_cases.h"

#include "compute_test/compute_test_launch_cases.h"

#include "compute_test/compute_test_launch_cases_2.h"

#include "compute_test/compute_test_fake_cases.h"

#include "compute_test/compute_test_queue_cases.h"

