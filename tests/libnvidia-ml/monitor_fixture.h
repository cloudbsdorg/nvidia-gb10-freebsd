/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVML_TEST_MONITOR_FIXTURE_H
#define NVML_TEST_MONITOR_FIXTURE_H

/* Nonzero, distinct measurements. The memory values exceed 32 bits. */
#define FIXTURE_GPU_BUSY 76u
#define FIXTURE_MEMORY_BUSY 32u
#define FIXTURE_ENCODER_BUSY 13u
#define FIXTURE_DECODER_BUSY 27u
#define FIXTURE_MEMORY_TOTAL 17179869184ull
#define FIXTURE_MEMORY_FREE 10737418240ull
#define FIXTURE_MEMORY_USED (FIXTURE_MEMORY_TOTAL - FIXTURE_MEMORY_FREE)
#define FIXTURE_PSTATE 3
/* The members a driver that reports them would fill (FAKE_NVRM_MONITOR_FULL):
 * power in mW, temperature in C, clocks in MHz. */
#define FIXTURE_POWER_DRAW_MW 187500ull
#define FIXTURE_POWER_LIMIT_MW 250000ull
#define FIXTURE_TEMPERATURE_C 61ull
#define FIXTURE_CLOCK_SM_MHZ 2520ull
#define FIXTURE_CLOCK_MEMORY_MHZ 1313ull
#define FIXTURE_CLOCK_VIDEO_MHZ 1950ull
/* A power value that does not fit the 32 bits of the NVML call. */
#define FIXTURE_POWER_TOO_WIDE (1ull << 33)
/* A performance state past the highest NVML numbers (P15). */
#define FIXTURE_PSTATE_TOO_BIG 20

/* A utilization sample outside the percentage range. */
#define FIXTURE_INVALID_PERCENT 101u
#endif
