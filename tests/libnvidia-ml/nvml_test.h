/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef NVML_TEST_H
#define NVML_TEST_H

#include "nvml.h"

void check(int condition, const char *what);
void *symbol(const char *name);

#define CALL(type, name) ((type)symbol(name))

void check_unsupported(nvmlDevice_t device, nvmlDevice_t bad);
void check_monitor_arguments(nvmlDevice_t device, nvmlDevice_t bad);

void check_monitor_values(nvmlDevice_t device, nvmlDevice_t unavailable);
void check_reported_values(nvmlDevice_t device, nvmlDevice_t too_wide);
void check_monitor_failure(nvmlDevice_t device);
void check_selectors(nvmlDevice_t device);
void check_before_start(nvmlDevice_t handle);
void check_unreadable_handle(void);
void check_monitor_notsup(nvmlDevice_t device);
void check_pstate_unknown(nvmlDevice_t device);

#endif
