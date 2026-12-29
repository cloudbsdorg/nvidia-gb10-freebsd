/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The profiles of the synthetic devices: the data of the fake provider.
 * Every value is synthetic test data; no hardware was measured for it.  The
 * provider (cuda_fake.c) selects from this table and holds no profile value
 * of its own, so a device is added here and nowhere else.
 */
#include "cuda_fake_internal.h"

/* The profile the provider uses when the environment names none. */
const char *const fake_default_profile = "gb206";

const fake_profile fake_profiles[] = {
	{
		.profile = "gb206",
		.name = "cuda-native fake GB206",
		.uuid = { 0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
		    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 },
		.memory = 16 * FAKE_GIB,
		.compute_major = 12,
		.compute_minor = 0,
		.multiprocessors = 36,
		.integrated = 0,
		.pci_domain = 0,
		.pci_bus = 1,
		.pci_device = 0,
		.pci_function = 0,
		.listed = 1
	},
	{
		.profile = "gb10",
		.name = "cuda-native fake GB10",
		.uuid = { 0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
		    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02 },
		.memory = 128 * FAKE_GIB,
		.compute_major = 12,
		.compute_minor = 1,
		.multiprocessors = 48,
		.integrated = 1,
		.pci_domain = 15,
		.pci_bus = 1,
		.pci_device = 0,
		.pci_function = 0,
		.listed = 1
	},
#ifdef CUDA_NATIVE_TESTING
	/* Each half of this device spans multiple synthetic address steps. */
	{ .profile = "tiny", .name = "capacity test", .memory = 16 * 1024,
	    .compute_major = 12, .multiprocessors = 1,
	    /* Pinned host memory draws from the same pool. */
	    .integrated = 1 },
	{
		.profile = "utf8",
		.name = "cuda-native fake \xE2\x84\xA2 \xC3\xA9 \xFF "
		    "\x01\x7F",
		.uuid = { 0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
		    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03 },
		.memory = 16 * FAKE_GIB,
		.compute_major = 12,
		.compute_minor = 0,
		.multiprocessors = 36,
		.integrated = 0,
		.pci_domain = 0,
		.pci_bus = 1,
		.pci_device = 0,
		.pci_function = 0,
		.listed = 0
	}
#endif
};

const size_t fake_profile_count =
    sizeof(fake_profiles) / sizeof(fake_profiles[0]);
