/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The output of the tool: the text a person reads and the JSON a machine
 * reads.  The two JSON modes share one schema, cuda-native-info/1; the
 * schema itself is printed by --schema and is the file the Makefile checks
 * the tool against.
 */
#include <inttypes.h>
#include <stdio.h>

#include "cuda-native-info-internal.h"
#include "escape.h"

static const char schema_text[] =
#include "schema.inc"
;

/* The schema of the output of the tool, as the tool prints it. */
void
cuda_native_info_emit_schema(void)
{
	fputs(schema_text, stdout);
}

static void
json_version(const cuda_native_version *version)
{
	char text[sizeof(version->string)];

	if (cuda_version_format(version, text, sizeof(text)) != 0)
		text[0] = '\0';
	printf("{\"string\":");
	escaped_string(text);
	printf(",\"major\":%" PRIu32 ",\"minor\":%" PRIu32
	    ",\"patch\":%" PRIu32 "}", version->major, version->minor,
	    version->patch);
}

static void
json_common(const native_info *info, const char *kind)
{
	printf("{\"schema\":\"" NATIVE_INFO_SCHEMA "\",\"kind\":");
	escaped_string(kind);
	printf(",\"backend\":");
	escaped_string(info->backend);
	printf(",\"cuda_version\":");
	json_version(&info->cuda);
	printf(",\"cuda_native_version\":");
	json_version(&info->native);
	printf(",\"device_count\":%d", info->count);
	/* The raw filter is reported so a truncated list can be explained. */
	if (info->visibility != NULL) {
		printf(",\"visibility_filter\":");
		escaped_string(info->visibility);
	}
}

static void
json_device(const device_info *device)
{
	const char *name;
	size_t a;

	printf("{\"schema\":\"" NATIVE_INFO_SCHEMA "\",\"kind\":\"device\","
	    "\"ordinal\":%d,\"name\":", device->ordinal);
	escaped_string(device->name);
	printf(",\"uuid\":");
	escaped_string(device->uuid);
	printf(",\"total_memory_bytes\":%zu,\"attributes\":{", device->memory);
	/* Time: O(attributes); Space: O(1). */
	for (a = 0; a < NATIVE_INFO_ATTRIBUTE_COUNT; a++) {
		name = cuda_native_info_attributes[a].name;
		if (a != 0)
			putchar(',');
		escaped_string(name);
		if (device->attribute_supported[a])
			printf(":%d", device->attributes[a]);
		else
			fputs(":null", stdout);
	}
	fputs("}}", stdout);
}

void
cuda_native_info_emit_json(const native_info *info)
{
	int i;

	json_common(info, "document");
	fputs(",\"devices\":[", stdout);
	for (i = 0; i < info->count; i++) {
		if (i != 0)
			putchar(',');
		json_device(&info->devices[i]);
	}
	fputs("]}\n", stdout);
}

void
cuda_native_info_emit_jsonl(const native_info *info)
{
	int i;

	json_common(info, "header");
	fputs("}\n", stdout);
	for (i = 0; i < info->count; i++) {
		json_device(&info->devices[i]);
		putchar('\n');
	}
	printf("{\"schema\":\"" NATIVE_INFO_SCHEMA "\",\"kind\":\"end\","
	    "\"count\":%d}\n", info->count);
}

void
cuda_native_info_emit_text(const native_info *info)
{
	const char *visibility = info->visibility;
	const char *name;
	int i;
	size_t a;

	printf("backend %s\n", info->backend);
	printf("cuda_version %s (%" PRIu32 ", %" PRIu32 ", %" PRIu32 ")\n",
	    info->cuda.string, info->cuda.major, info->cuda.minor,
	    info->cuda.patch);
	printf("cuda_native_version %s (%" PRIu32 ", %" PRIu32 ", %" PRIu32
	    ")\n", info->native.string, info->native.major, info->native.minor,
	    info->native.patch);
	printf("device_count %d\n", info->count);
	/* The filter names the devices the library was asked to expose, not the
	 * devices it exposes; it is escaped so no control byte reaches the
	 * terminal. */
	if (visibility != NULL) {
		printf("visibility_filter ");
		escaped_string(visibility);
		printf("\n");
	}
	if (info->count == 0) {
		if (visibility != NULL) {
			printf("no CUDA devices are visible (filtered by "
			    "CUDA_VISIBLE_DEVICES=");
			escaped_string(visibility);
			printf("; see libcuda(3))\n");
		} else
			printf("no CUDA devices are visible\n");
	}
	for (i = 0; i < info->count; i++) {
		const device_info *device = &info->devices[i];

		printf("GPU %d\n", device->ordinal);
		printf("  name %s\n", device->name);
		printf("  uuid %s\n", device->uuid);
		printf("  total_memory_bytes %zu\n", device->memory);
		/* Time: O(attributes); Space: O(1). */
		for (a = 0; a < NATIVE_INFO_ATTRIBUTE_COUNT; a++) {
			name = cuda_native_info_attributes[a].name;
			if (device->attribute_supported[a])
				printf("  %s %d\n", name, device->attributes[a]);
			else
				printf("  %s unsupported\n", name);
		}
	}
}
