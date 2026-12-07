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

#endif
