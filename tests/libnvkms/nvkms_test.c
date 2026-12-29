/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_test.c - the host tests of libnvkms: the context, the GPUs, the
 * device, the disps, the connectors, the heads, the EDID, the modes, the
 * versions, the names and every error the library can return.  The fake
 * backend answers; no hardware and no driver are needed.
 *
 * Every case has a control: a case that must fail, or a value that must be
 * unavailable, so a test that cannot fail is visible.
 */
#include <sys/types.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvkms/nvkms.h>
#include <nvkms/nvkms_json.h>

static int checks;
static int failures;

static void
check(int ok, const char *name)
{
	checks++;
	if (ok) {
		printf("ok   %s\n", name);
		return;
	}
	failures++;
	printf("FAIL %s\n", name);
}

/* Open the fake backend; the fixtures are linked into the library. */
static nvkms_ctx *
open_fake(char *err, size_t errlen)
{
	nvkms_open_opts opts;
	nvkms_ctx *ctx = NULL;

	memset(&opts, 0, sizeof(opts));
	opts.backend = "fake";
	if (nvkms_open(&ctx, &opts, err, errlen) != NVKMS_OK)
		return (NULL);
	return (ctx);
}

/* ---- the context -------------------------------------------------------- */

#include "nvkms_test/nvkms_test_core_cases.h"

#include "nvkms_test/nvkms_test_display_cases.h"

#include "nvkms_test/nvkms_test_names_and_faults_cases.h"

int
main(void)
{
	test_open();
	test_gpus();
	test_device();
	test_versions();
	test_connectors();
	test_edid();
	test_modes();
	test_names();
	test_faults();
	test_json();
	printf("nvkms_test: %d checks, %d failed\n", checks, failures);
	return (failures == 0 ? 0 : 1);
}
