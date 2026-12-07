/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_bound.c - how many bytes at a pointer the reader may read: the
 * PT_LOAD segment of the loaded object that holds it, or a mapping a program
 * registered for a container it built in memory of its own.
 */
#include <stdatomic.h>
#include <stdlib.h>

#include <link.h>

#include "cnfatbin.h"

/*
 * The mappings a program has told us about.  A container a program built in
 * memory of its own is in no loaded object, so the bound on the reads the
 * reader makes there comes from here.
 */
#define CNFATBIN_MAX_MAPPINGS	16

struct cnfatbin_mapping {
	const uint8_t *base;
	size_t length;
};

static struct cnfatbin_mapping cnfatbin_mappings[CNFATBIN_MAX_MAPPINGS];
static size_t cnfatbin_mapping_count;
static atomic_flag cnfatbin_mapping_lock = ATOMIC_FLAG_INIT;

/* Time: O(1).  Space: O(1). */
static void
mapping_lock(void)
{
	while (atomic_flag_test_and_set_explicit(&cnfatbin_mapping_lock,
	    memory_order_acquire))
		;
}

/* Time: O(1).  Space: O(1). */
static void
mapping_unlock(void)
{
	atomic_flag_clear_explicit(&cnfatbin_mapping_lock, memory_order_release);
}

/*
 * The bytes at the pointer that a registered mapping allows us to read, or
 * zero when the pointer is in no registered mapping.
 */
static size_t
registered_bound(const uint8_t *data)
{
	uintptr_t target = (uintptr_t)data;
	size_t bound = 0;
	size_t i;

	mapping_lock();
	/* Time: O(registered mappings).  Space: O(1). */
	for (i = 0; i < cnfatbin_mapping_count; i++) {
		uintptr_t base = (uintptr_t)cnfatbin_mappings[i].base;
		size_t length = cnfatbin_mappings[i].length;

		if (target < base || target - base >= length)
			continue;
		bound = length - (size_t)(target - base);
		break;
	}
	mapping_unlock();
	return bound;
}

/* What the search of the loaded objects looks for. */
struct bound_search {
	uintptr_t target;
	size_t bound;
};

/*
 * The PT_LOAD segment of one loaded object that holds the pointer ends
 * where the readable bytes of that object end.
 */
static int
bound_in_object(struct dl_phdr_info *info, size_t size, void *argument)
{
	struct bound_search *search = argument;
	size_t i;

	(void)size;
	/* Time: O(segments in the object).  Space: O(1). */
	for (i = 0; i < info->dlpi_phnum; i++) {
		const ElfW(Phdr) *header = &info->dlpi_phdr[i];
		uintptr_t low, high;

		if (header->p_type != PT_LOAD || header->p_memsz == 0)
			continue;
		low = (uintptr_t)info->dlpi_addr + (uintptr_t)header->p_vaddr;
		high = low + (uintptr_t)header->p_memsz;
		if (search->target < low || search->target >= high)
			continue;
		search->bound = (size_t)(high - search->target);
		return 1;
	}
	return 0;
}

/*
 * The bytes at the pointer that the object which holds it allows us to
 * read, or zero when the pointer is in no loaded object.
 */
static size_t
object_bound(const uint8_t *data)
{
	struct bound_search search;

	search.target = (uintptr_t)data;
	search.bound = 0;
	dl_iterate_phdr(bound_in_object, &search);
	return search.bound;
}

size_t
cnfatbin_bound(const void *data)
{
	size_t bound;

	if (data == NULL)
		return 0;
	/* The object that holds the pointer is the authority: its PT_LOAD
	 * segment says how far the readable bytes go.  A registered mapping
	 * is only the way out for a pointer that is in no loaded object at
	 * all, so a registration can never widen the bound of a pointer that
	 * a loaded object already bounds. */
	bound = object_bound(data);
	if (bound == 0)
		bound = registered_bound(data);
	if (bound > CNFATBIN_MAX_SIZE)
		bound = CNFATBIN_MAX_SIZE;
	return bound;
}

int
cnfatbin_register_mapping(const void *base, size_t length)
{
	int recorded = -1;

	if (base == NULL || length == 0)
		return -1;
	mapping_lock();
	if (cnfatbin_mapping_count < CNFATBIN_MAX_MAPPINGS) {
		cnfatbin_mappings[cnfatbin_mapping_count].base = base;
		cnfatbin_mappings[cnfatbin_mapping_count].length = length;
		cnfatbin_mapping_count++;
		recorded = 0;
	}
	mapping_unlock();
	return recorded;
}
