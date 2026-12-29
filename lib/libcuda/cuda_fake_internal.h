/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_fake_internal.h - what the files of the fake provider share: the
 * shape of a profile, the table of the profiles (the fixture
 * test/fixtures/cuda_fake_profiles.c), the selection, and the memory and
 * launch backends.
 */
#ifndef CUDA_NATIVE_CUDA_FAKE_INTERNAL_H_
#define CUDA_NATIVE_CUDA_FAKE_INTERNAL_H_

#include <stddef.h>

#include "cuda_internal.h"

/* One gibibyte, the unit the memory of a profile is written in. */
#define FAKE_GIB ((size_t)1 << 30)

typedef struct fake_profile {
	const char *profile;
	const char *name;
	unsigned char uuid[16];
	size_t memory;
	int compute_major;
	int compute_minor;
	int multiprocessors;
	int integrated;
	int pci_domain;
	int pci_bus;
	int pci_device;
	unsigned pci_function;
	/* Listed profiles are the ones the library advertises; a profile
	 * reserved for the library's own tests is accepted but not listed. */
	unsigned listed;
} fake_profile;

/* The profiles the provider knows (the fixture) and how many there are. */
extern const fake_profile fake_profiles[];
extern const size_t fake_profile_count;

/* The profile the provider uses when the environment names none: a key of
 * the table. */
extern const char *const fake_default_profile;

/* The profile of a selected device, or null when the index is past the
 * selection. */
const fake_profile *cuda_fake_selected(unsigned index);

int cuda_fake_uses_host_pages(void);

/* The memory and launch backends of the provider table. */
extern const cuda_mem_ops cuda_fake_mem_ops;
extern const cuda_launch_ops cuda_fake_launch_ops;

#endif
