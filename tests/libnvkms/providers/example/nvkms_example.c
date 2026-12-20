/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Independent provider used to test registration with one build-list entry.
 */
#include "nvkms_backend.h"

static int
example_open(nvkms_backend **be, const nvkms_open_opts *opts, char *err,
    size_t len)
{
	(void)opts;
	*be = NULL;
	nvkms_set_err(err, len, "example provider reached");
	return (NVKMS_E_NOSUP);
}

const nvkms_backend_ops nvkms_example_ops = {
	.name = "example",
	.open = example_open,
};
