/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef _NVKMS_TEXT_H_
#define _NVKMS_TEXT_H_

#include <stddef.h>

/* Driver and EDID fields are byte strings. Preserve printable ASCII. */
static inline char
nvkms_printable_byte(unsigned char c)
{
	return (c >= ' ' && c <= '~' ? (char)c : '?');
}

static inline void
nvkms_copy_printable(char *dst, size_t len, const char *src, size_t width)
{
	size_t i;

	for (i = 0; i + 1 < len && i < width && src[i] != '\0'; i++)
		dst[i] = nvkms_printable_byte((unsigned char)src[i]);
	dst[i] = '\0';
}

#endif
