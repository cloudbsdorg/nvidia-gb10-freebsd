/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_monitor_json_priv.h - what the files of the JSON output of gpu-smi
 * share (nvrm_monitor_json.c, nvrm_monitor_schema.c).
 */
#ifndef NVRM_MONITOR_JSON_PRIV_H
#define NVRM_MONITOR_JSON_PRIV_H

#include "nvrm_internal.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MONITOR_SCHEMA_ID	"gpu-smi.v1"
#define MONITOR_SCHEMA_MINOR	0
#define MONITOR_SCHEMA_VERSION	"1." NVRM_STRINGIFY(MONITOR_SCHEMA_MINOR)
#define MONITOR_TOOL		"gpu-smi"
/* The last error code in the schema: a later one is a new schema version. */
#define MONITOR_LAST_ERROR	NVRM_E_NOENT
_Static_assert(MONITOR_LAST_ERROR + 1 == NVRM_E_AGAIN,
    "a new error code before NVRM_E_AGAIN needs a new monitor schema version");

#endif
