/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the tool share: the attributes the tool reports and the
 * record of a device.  The concerns are one file each: cuda-native-info.c
 * (the command line), cuda-native-info-query.c (the query of the driver)
 * and cuda-native-info-output.c (the text and the JSON).
 */
#ifndef CUDA_NATIVE_INFO_INTERNAL_H_
#define CUDA_NATIVE_INFO_INTERNAL_H_

#include <stddef.h>

#include "cuda_internal.h"

/* The number of device attributes the tool reports. */
#define NATIVE_INFO_ATTRIBUTE_COUNT 13

typedef struct attribute_spec {
	CUdevice_attribute attribute;
	const char *name;
} attribute_spec;

typedef struct device_info {
	int ordinal;
	char name[128];
	char uuid[41];
	size_t memory;
	int attributes[NATIVE_INFO_ATTRIBUTE_COUNT];
	unsigned char attribute_supported[NATIVE_INFO_ATTRIBUTE_COUNT];
} device_info;

typedef struct native_info {
	const char *backend;
	const char *visibility;
	cuda_native_version cuda;
	cuda_native_version native;
	int count;
	device_info devices[CUDA_NATIVE_MAX_DEVICES];
} native_info;

/* The schema of the output of the tool: the name every record carries.
 * The build checks it against the schema the tool prints. */
#define NATIVE_INFO_SCHEMA "cuda-native-info/1"

/* The attributes the tool reports, in the order it reports them. */
extern const attribute_spec cuda_native_info_attributes[];
/* The query of the driver. */
CUresult cuda_native_info_query(native_info *info);
/* The schema of the output, as the tool prints it. */
void cuda_native_info_emit_schema(void);
/* The text and the JSON of a report. */
void cuda_native_info_emit_text(const native_info *info);
void cuda_native_info_emit_json(const native_info *info);
void cuda_native_info_emit_jsonl(const native_info *info);

#endif
