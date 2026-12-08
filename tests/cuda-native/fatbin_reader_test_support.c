/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_support.c - the counters the writers and the readers of the containers
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"

static int passed = 0;
static int failures = 0;

static void
ok(const char *name)
{
	passed++;
	printf("ok   %s\n", name);
}

static void
bad(const char *name)
{
	failures++;
	printf("FAIL %s\n", name);
}

/* Write a little-endian 16 bit value into a buffer. */
static void
put_le16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value & 0xff);
	p[1] = (uint8_t)((value >> 8) & 0xff);
}

/* Write a little-endian 32 bit value into a buffer. */
static void
put_le32(uint8_t *p, uint32_t value)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}

/* Write a little-endian 64 bit value into a buffer. */
static void
put_le64(uint8_t *p, uint64_t value)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}

/* Read a little-endian 64 bit value from a buffer. */
static uint64_t
get_le64(const uint8_t *p)
{
	uint64_t value = 0;
	int i;

	for (i = 0; i < 8; i++)
		value |= (uint64_t)p[i] << (8 * i);
	return value;
}

/*
 * Build a container with one PTX member, one PTX member with an a suffix and
 * one cubin member.  The caller frees the result with cnfatbin_buffer_free().
 */
static uint8_t *
build_container(size_t *size, size_t *member_count, size_t *ptx_size)
{
	static const char ptx[] =
	    ".target sm_120\n.visible .entry k() { ret; }\n";
	static const char cubin[] = "CUDA-NATIVE-STUB-CUBIN 1\npayload\n";
	struct cnfatbin_input inputs[3];
	uint8_t *buffer = NULL;
	size_t total = 0;

	memset(inputs, 0, sizeof(inputs));
	inputs[0].kind = CNFATBIN_KIND_PTX;
	inputs[0].sm = 120;
	inputs[0].data = (const uint8_t *)ptx;
	inputs[0].size = sizeof(ptx) - 1;
	inputs[1].kind = CNFATBIN_KIND_PTX;
	inputs[1].sm = 121;
	inputs[1].suffix = 'a';
	inputs[1].data = (const uint8_t *)ptx;
	inputs[1].size = sizeof(ptx) - 1;
	inputs[2].kind = CNFATBIN_KIND_CUBIN;
	inputs[2].sm = 120;
	inputs[2].data = (const uint8_t *)cubin;
	inputs[2].size = sizeof(cubin) - 1;
	if (cnfatbin_write(inputs, 3, &buffer, &total) != CNFATBIN_OK)
		return NULL;
	*size = total;
	*member_count = 3;
	*ptx_size = sizeof(ptx) - 1;
	return buffer;
}

/* A copy of a container, so one test can change it without touching others. */
static uint8_t *
copy_bytes(const uint8_t *data, size_t size)
{
	uint8_t *copy = malloc(size);

	if (copy == NULL)
		return NULL;
	memcpy(copy, data, size);
	return copy;
}

/*
 * The list of crafted containers.  It is filled as the cases are built, and
 * --write-cases writes every container in it.
 */
static void add_case(const char *name, uint8_t *data, size_t size);

/* Open a container and report the error it gives. */
static enum cnfatbin_error
open_copy(const uint8_t *data, size_t size)
{
	struct cnfatbin_container container;
	enum cnfatbin_error err;

	err = cnfatbin_open(data, size, &container);
	if (err == CNFATBIN_OK)
		cnfatbin_close(&container);
	return err;
}
