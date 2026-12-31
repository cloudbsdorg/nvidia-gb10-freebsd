/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_json_priv.h - what the files of the JSON output of nvrm-info share
 * (nvrm_json*.c).
 */
#ifndef NVRM_JSON_PRIV_H
#define NVRM_JSON_PRIV_H

#include "nvrm_internal.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The schema of the output.  The major is the contract line: it moves when
 * a published value changes (the family of a GPU is a chip family now, so
 * the values of major 1 are not the values of major 2).  The minor counts
 * the revisions of the line.  The identifier and the version string are
 * built from the two, so they cannot drift apart. */
#define SCHEMA_MAJOR	2
#define SCHEMA_MINOR	10
#define SCHEMA_ID	"nvrm-info/" NVRM_STRINGIFY(SCHEMA_MAJOR)
#define SCHEMA_VERSION	NVRM_STRINGIFY(SCHEMA_MAJOR) "." \
	NVRM_STRINGIFY(SCHEMA_MINOR)

#endif
