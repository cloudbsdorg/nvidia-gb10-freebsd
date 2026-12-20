/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>

#include <nvkms/nvkms_json.h>

#include "nvkms_schema.h"

void
nvkms_json_schema(FILE *fp)
{
	(void)fwrite(nvkms_schema, 1, sizeof(nvkms_schema), fp);
}
