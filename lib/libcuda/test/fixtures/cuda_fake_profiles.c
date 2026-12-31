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
	/*
	 * Devices of the other generations a library has to run on, named for the
	 * chip of the card; they are chosen by name (CUDA_NATIVE_FAKE_PROFILE) and
	 * are not in the default list.  The capability is what the chip tables of
	 * libnvrm give the family (ga10x 8.6, ad10x 8.9).
	 */
	{
		.profile = "ga106",
		.name = "cuda-native fake GA106",
		.uuid = { 0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
		    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04 },
		.memory = 12 * FAKE_GIB,
		.compute_major = 8,
		.compute_minor = 6,
		.multiprocessors = 28,
		.integrated = 0,
		.pci_domain = 0,
		.pci_bus = 1,
		.pci_device = 0,
		.pci_function = 0,
		.listed = 0
	},
	{
		.profile = "ad102",
		.name = "cuda-native fake AD102",
		.uuid = { 0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
		    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05 },
		.memory = 24 * FAKE_GIB,
		.compute_major = 8,
		.compute_minor = 9,
		.multiprocessors = 128,
		.integrated = 0,
		.pci_domain = 0,
		.pci_bus = 1,
		.pci_device = 0,
		.pci_function = 0,
		.listed = 0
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
