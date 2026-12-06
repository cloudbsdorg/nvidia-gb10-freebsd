/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <string.h>

#include "cuda_internal.h"

/* A UUID is 16 bytes, printed as 8-4-4-4-12 hex digits: a dash is written
 * before each byte that starts a group after the first. */
#define UUID_BYTES		16
#define UUID_GROUP2_START	4
#define UUID_GROUP3_START	6
#define UUID_GROUP4_START	8
#define UUID_GROUP5_START	10
#define UUID_PREFIX		"GPU-"
#define NIBBLE_BITS		4
#define NIBBLE_MASK		0xf

void
cuda_uuid_text(const CUuuid *uuid, char text[41])
{
	static const char hex[] = "0123456789abcdef";
	const unsigned char *bytes = (const unsigned char *)uuid->bytes;
	unsigned i, position = sizeof(UUID_PREFIX) - 1;

	memcpy(text, UUID_PREFIX, sizeof(UUID_PREFIX) - 1);
	/* Time: O(1), Space: O(1): a UUID always contains 16 bytes. */
	for (i = 0; i < UUID_BYTES; i++) {
		if (i == UUID_GROUP2_START || i == UUID_GROUP3_START ||
		    i == UUID_GROUP4_START || i == UUID_GROUP5_START)
			text[position++] = '-';
		text[position++] = hex[bytes[i] >> NIBBLE_BITS];
		text[position++] = hex[bytes[i] & NIBBLE_MASK];
	}
	text[position] = '\0';
}
