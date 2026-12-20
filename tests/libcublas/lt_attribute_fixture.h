/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_LT_ATTRIBUTE_FIXTURE_H
#define CUBLAS_LT_ATTRIBUTE_FIXTURE_H

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <cublasLt.h>

typedef cublasStatus_t (*lt_attribute_reader)(const void *, int, void *,
    size_t, size_t *);

static inline void
check_lt_attribute_value(lt_attribute_reader read, const void *object,
    int attr, const void *expected, size_t width)
{
	unsigned char value[sizeof(uint64_t)];
	unsigned char untouched[sizeof(value)];
	size_t written = SIZE_MAX;

	assert(width <= sizeof(value));
	memset(untouched, UCHAR_MAX, sizeof(untouched));
	memcpy(value, untouched, sizeof(value));
	assert(read(object, attr, NULL, 0, &written) == CUBLAS_STATUS_SUCCESS);
	assert(written == width);
	assert(read(object, attr, value, 0, &written) == CUBLAS_STATUS_SUCCESS);
	assert(written == width);
	assert(memcmp(value, untouched, sizeof(value)) == 0);
	assert(read(object, attr, value, width, &written) == CUBLAS_STATUS_SUCCESS);
	assert(written == width);
	assert(memcmp(value, expected, width) == 0);
	assert(memcmp(value + width, untouched + width, sizeof(value) - width) == 0);
	memcpy(value, untouched, sizeof(value));
	assert(read(object, attr, value, width, NULL) == CUBLAS_STATUS_SUCCESS);
	assert(memcmp(value, expected, width) == 0);
	assert(memcmp(value + width, untouched + width, sizeof(value) - width) == 0);
}

#endif
