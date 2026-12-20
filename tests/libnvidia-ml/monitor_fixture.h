/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVML_MONITOR_FIXTURE_H
#define NVML_MONITOR_FIXTURE_H

/* Framebuffer byte counts above the 32-bit range. */
#define FIXTURE_BYTES_PER_GIB (1ULL << 30)
#define FIXTURE_TOTAL_BYTES (8 * FIXTURE_BYTES_PER_GIB)
#define FIXTURE_FREE_BYTES (6 * FIXTURE_BYTES_PER_GIB)
/* Distinct engine samples and a sample outside the percentage range. */
#define FIXTURE_GPU_PERCENT 37u
#define FIXTURE_MEMORY_PERCENT 62u
#define FIXTURE_INVALID_PERCENT 101u
#endif
