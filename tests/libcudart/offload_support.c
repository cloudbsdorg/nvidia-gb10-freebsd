/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_support.c - the harness of the container test
 */
#include <sys/mman.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda_runtime_api.h>
#include "cnfatbin.h"
#include "cudart_internal.h"
#include "../libcuda/t.h"

#define FATBIN_WRAPPER_MAGIC 0x466243b1

struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#ifdef COUNT_ALLOC
/* The allocations that are alive: --wrap puts these in front of the
 * allocator for every object of the program. */
static atomic_long live_blocks;
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);
char *__real_strdup(const char *);

void *
__wrap_malloc(size_t n)
{
	void *p = __real_malloc(n);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void *
__wrap_calloc(size_t a, size_t b)
{
	void *p = __real_calloc(a, b);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void *
__wrap_realloc(void *old, size_t n)
{
	void *p = __real_realloc(old, n);

	if (p != NULL && old == NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void
__wrap_free(void *p)
{
	if (p != NULL)
		atomic_fetch_sub(&live_blocks, 1);
	__real_free(p);
}

char *
__wrap_strdup(const char *s)
{
	char *p = __real_strdup(s);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}
#endif

static dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 d;

	d.x = x;
	d.y = y;
	d.z = z;
	return (d);
}

static const char vadd_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".visible .entry vadd(.param .u64 p)\n{\n\tret;\n}\n";
static const char older_ptx[] =
    ".version 7.0\n.target sm_90\n.address_size 64\n"
    ".visible .entry vadd(.param .u64 p)\n{\n\tret;\n}\n";

/* The container sits in the data of the program, inside a loaded object:
 * that is where the runtime allows a registration to read. */
#define IMAGE_MAX 4096
static uint8_t image[IMAGE_MAX] __attribute__((aligned(8)));

static uint64_t
get64(const uint8_t *p)
{
	uint64_t v = 0;
	int i;

	for (i = 7; i >= 0; i--)
		v = (v << 8) | p[i];
	return (v);
}

static void
put64(uint8_t *p, uint64_t v)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

static void
put32(uint8_t *p, uint32_t v)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

/* Build a container with the writer of the SDK.  A cubin member first, then
 * the PTX of sm_120, and when more is asked the PTX of sm_90 after it. */
static size_t
build(int with_older, uint8_t *out, size_t room)
{
	static const uint8_t cubin[] = CNFATBIN_CUBIN_MAGIC "ELF-ish";
	struct cnfatbin_input in[3];
	uint8_t *buffer = NULL;
	size_t size = 0, count = 0;

	memset(in, 0, sizeof(in));
	in[count].kind = CNFATBIN_KIND_CUBIN;
	in[count].sm = 120;
	in[count].data = cubin;
	in[count].size = sizeof(cubin) - 1;
	count++;
	in[count].kind = CNFATBIN_KIND_PTX;
	in[count].sm = 120;
	in[count].data = (const uint8_t *)vadd_ptx;
	in[count].size = sizeof(vadd_ptx) - 1;
	count++;
	if (with_older) {
		in[count].kind = CNFATBIN_KIND_PTX;
		in[count].sm = 90;
		in[count].data = (const uint8_t *)older_ptx;
		in[count].size = sizeof(older_ptx) - 1;
		count++;
	}
	if (cnfatbin_write(in, count, &buffer, &size) != CNFATBIN_OK)
		return (0);
	if (size > room) {
		cnfatbin_buffer_free(buffer, size);
		return (0);
	}
	memcpy(out, buffer, size);
	cnfatbin_buffer_free(buffer, size);
	return (size);
}

/* The scan of a copy of exactly size bytes, on the heap: a read past the
 * end is a report of the sanitizer. */
static int
scan_exact(const uint8_t *data, size_t size, struct cudart_container_info *info)
{
	uint8_t *copy = malloc(size == 0 ? 1 : size);
	int rc;

	if (copy == NULL)
		abort();
	if (size > 0)
		memcpy(copy, data, size);
	rc = cudart_offload_scan(copy, size, info);
	free(copy);
	return (rc);
}

static int
has(const char *haystack, const char *needle)
{
	return (strstr(haystack, needle) != NULL);
}

/* A scan that must be refused, with a reason that says what is wrong. */
static void
refused(const char *what, const uint8_t *data, size_t size, const char *reason)
{
	struct cudart_container_info info;
	int rc = scan_exact(data, size, &info);

	t_checks++;
	if (rc != -1 || info.error[0] == '\0' || !has(info.error, reason)) {
		t_fails++;
		printf("FAIL %s: rc=%d error=\"%s\", want a refusal naming "
		    "\"%s\"\n", what, rc, info.error, reason);
	}
}
