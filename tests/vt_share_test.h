/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _VT_SHARE_TEST_H_
#define _VT_SHARE_TEST_H_
#include <sys/types.h>
#include <sys/sbuf.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vt_share_core.h"

#define CHECK(condition, message) \
	check((condition), #condition, __LINE__, (message))

/* Shared between the files of this module. */
extern unsigned int checks;
extern unsigned int failures;
extern const char *json_path;
extern const char *escape_path;
void check(int condition, const char *expression, unsigned int line, const char *message);
void group_ok(unsigned int before, const char *name);
int config_same(const struct vsc_config *a, const struct vsc_config *b);
struct vsc_output make_output(const char *id);
struct vsc_output *find_output(struct vsc_output *outs, unsigned int n, const char *id);
void test_version(void);
void test_ids(void);
void test_connector_and_decimal(void);
void test_parsers(void);
void test_bad_output_item(void);
void test_fb_alignment(void);
void test_formatters(void);
void test_absent(void);
void test_selection_basic(void);
void test_selection_retire(void);
void test_selection_firmware_gpu(void);
void test_selection_permutations(void);
void test_layout(void);
void test_blit(void);
void test_blit_guards(void);
void test_json(void);
void test_backend_release(void);

#endif
