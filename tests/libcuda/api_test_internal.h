/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef LIBCUDA_API_TEST_INTERNAL_H_
#define LIBCUDA_API_TEST_INTERNAL_H_

#include <cuda.h>

/* api_test_internal.h - the declarations the units of the api_test program
 * share.
 *
 * The program is built from one unit per concern.  Every unit includes
 * t_shared.h, so the checks of every unit count into the same total, and
 * this header names what more than one unit uses: the helpers that two
 * units call, the values two units compare against, and the test of every
 * mode, which the main unit dispatches.
 *
 * A helper that one unit alone uses keeps its "static" and stays in that
 * unit; only what is shared is named here.
 */

/* The attribute of a device: the query and the value the device reports. */
void check_attribute(CUdevice dev, CUdevice_attribute attribute, int expected);

/* The proc-address API: the lookup of an exported name. */
void check_proc_api(void);

/* The UUID of the devices of the synthetic provider. */
extern const unsigned char gb206_uuid[16];
extern const unsigned char gb10_uuid[16];

/* The tests of the modes, one per unit. */
int core_test(void);
int native_queries_test(void);
int profiles_test(void);
int threads_test(void);
int init_race_test(void);
int init_stress_test(void);
int init_observer_test(void);
int provider_race_test(void);
int providers_test(void);
int init_reason_test(void);
int preinit_reason_test(void);
int limit_refusal_test(void);
int proc_preinit_test(void);
int proc_version_test(void);
int proc_from_stdin_test(void);
int attribute_error_test(void);
int visibility_cap_test(void);
int nvrm_test(void);
int nvrm_absent_test(void);
int memory_test(void);
int backend_name_test(void);
int failed_init_test(CUresult expected, const char *name);
int order_test(int argc, char **argv, int uuids);

#endif
