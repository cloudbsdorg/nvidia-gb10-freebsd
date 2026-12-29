/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Deterministic devices for tests and documentation examples.  Every value
 * is synthetic; this provider neither discovers nor accesses hardware.  This
 * file selects the profiles and answers the device calls; the profiles are
 * the fixture test/fixtures/cuda_fake_profiles.c, the memory model is
 * cuda_fake_memory.c and the launch recorder is cuda_fake_launch.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cuda_internal.h"
#include "cuda_fake_internal.h"
#include "cuda_sync_internal.h"
#include "cuda_vmm_internal.h"

/* The most profiles one selection may name.  The array of the selected
 * profiles below holds this many of them: the write of a selected profile
 * stops at the bound, and a selection that names more is counted, so the
 * registry refuses the count and names the reason. */
#define FAKE_MAX_PROFILES CUDA_NATIVE_MAX_PHYSICAL_DEVICES
/* The attributes every profile reports alike: the limits of one block. */
#define FAKE_MAX_THREADS_PER_BLOCK	1024
#define FAKE_WARP_SIZE			32
#define FAKE_SHARED_BYTES_PER_BLOCK	(48 * 1024)
#define FAKE_SHARED_BYTES_OPTIN		(99 * 1024)

static const fake_profile *selected[FAKE_MAX_PROFILES];
static unsigned selected_count;
/* The count of the devices the selection names, even when the selection
 * names more devices than the array above holds: the count saturates at the
 * limit plus one, the registry refuses such a count and names the reason,
 * and the devices are never addressed. */
static unsigned selected_total;

static const fake_profile *
profile_find(const char *name, size_t length)
{
	size_t i;

	/* Time: O(profiles * name length); Space: O(1). */
	for (i = 0; i < fake_profile_count; i++)
		if (strlen(fake_profiles[i].profile) == length &&
		    memcmp(fake_profiles[i].profile, name, length) == 0)
			return (&fake_profiles[i]);
	return (NULL);
}

int
cudaNativeFakeProfileKnown(const char *name, size_t length)
{
	if (name == NULL)
		return (0);
	return (profile_find(name, length) != NULL);
}

unsigned
cudaNativeFakeProfileCount(void)
{
	unsigned count = 0;
	size_t i;

	/* Time: O(profiles); Space: O(1). */
	for (i = 0; i < fake_profile_count; i++)
		if (fake_profiles[i].listed)
			count++;
	return (count);
}

const char *
cudaNativeFakeProfileName(unsigned index)
{
	unsigned seen = 0;
	size_t i;

	/* Time: O(profiles); Space: O(1). */
	for (i = 0; i < fake_profile_count; i++) {
		if (!fake_profiles[i].listed)
			continue;
		if (seen == index)
			return (fake_profiles[i].profile);
		seen++;
	}
	return (NULL);
}

const char *
cudaNativeFakeProfileDefault(void)
{
	return (fake_default_profile);
}

/* The provider applies the profile selection the registry hands it.  The
 * selection is the comma-separated list of profile names, or null when the
 * environment names none; then the provider uses its own default.  The
 * provider reports how many devices the selection names, even when that
 * number is above the number of devices the registry holds: the registry
 * refuses the count and names the reason, so the failure is not reported as
 * a provider error. */
static CUresult
fake_select(const char *list)
{
	const fake_profile *profile;
	const char *cursor, *comma;
	size_t length;
	unsigned count = 0;

	if (list == NULL)
		list = fake_default_profile;
	if (*list == '\0')
		return (CUDA_ERROR_INVALID_VALUE);
	selected_count = 0;
	selected_total = 0;
	cursor = list;
	/* Time: O(profile-list bytes); Space: O(1) besides selected[]. */
	for (;;) {
		comma = strchr(cursor, ',');
		length = comma == NULL ? strlen(cursor) : (size_t)(comma - cursor);
		profile = profile_find(cursor, length);
		if (profile == NULL) {
			/* A selection that names a profile the provider does
			 * not know is no selection: the count of the last
			 * one is not the count of this one. */
			selected_count = 0;
			selected_total = 0;
			return (CUDA_ERROR_INVALID_VALUE);
		}
		/* The count of the selection saturates at the limit plus
		 * one: a count that wrapped around would name a count below
		 * the limit for a selection that is above it, and the
		 * registry would accept a selection it must refuse. */
		if (count < FAKE_MAX_PROFILES)
			count++;
		else
			count = FAKE_MAX_PROFILES + 1;
		/* The array holds the limit's worth of profiles: the write
		 * stops at the bound, so a selection that names more cannot
		 * step past the array. */
		if (selected_count < FAKE_MAX_PROFILES)
			selected[selected_count++] = profile;
		if (comma == NULL)
			break;
		cursor = comma + 1;
	}
	selected_total = count;
	return (CUDA_SUCCESS);
}

static CUresult
fake_enumerate(unsigned *count)
{
#ifdef CUDA_NATIVE_TESTING
	const char *delay;
#endif

	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
#ifdef CUDA_NATIVE_TESTING
	delay = getenv("CUDA_NATIVE_FAKE_ENUM_DELAY_MS");
	if (delay != NULL && *delay != '\0') {
		unsigned long ms = strtoul(delay, NULL, 10);
		struct timespec request = {
			.tv_sec = (time_t)(ms / 1000),
			.tv_nsec = (long)(ms % 1000) * 1000000L
		};

		nanosleep(&request, NULL);
	}
#endif
	*count = selected_total;
	return (CUDA_SUCCESS);
}

static int
fake_valid(unsigned index)
{
	return (index < selected_count);
}

const fake_profile *
cuda_fake_selected(unsigned index)
{
	return (fake_valid(index) ? selected[index] : NULL);
}

static CUresult
fake_name(unsigned index, char *name, int len)
{
	if (!fake_valid(index) || name == NULL || len <= 0)
		return (CUDA_ERROR_INVALID_VALUE);
	if (snprintf(name, (size_t)len, "%s", selected[index]->name) < 0)
		return (CUDA_ERROR_UNKNOWN);
	return (CUDA_SUCCESS);
}

static CUresult
fake_uuid(unsigned index, CUuuid *uuid)
{
	if (!fake_valid(index) || uuid == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
#ifdef CUDA_NATIVE_TESTING
	if (getenv("CUDA_NATIVE_FAKE_UUID_ERROR") != NULL)
		return (CUDA_ERROR_UNKNOWN);
#endif
	memcpy(uuid->bytes, selected[index]->uuid, sizeof(uuid->bytes));
	return (CUDA_SUCCESS);
}

static CUresult
fake_memory(unsigned index, size_t *bytes)
{
	if (!fake_valid(index) || bytes == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*bytes = selected[index]->memory;
	return (CUDA_SUCCESS);
}

/* What the profile of the card says; the rest is the same on every fake card. */
static CUresult
fake_profile_attribute(const fake_profile *profile,
    CUdevice_attribute attribute, int *value)
{
	switch (attribute) {
	case CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT:
		*value = profile->multiprocessors;
		break;
	case CU_DEVICE_ATTRIBUTE_INTEGRATED:
		*value = profile->integrated;
		break;
	case CU_DEVICE_ATTRIBUTE_PCI_BUS_ID:
		*value = profile->pci_bus;
		break;
	case CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID:
		*value = profile->pci_device;
		break;
	case CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID:
		*value = profile->pci_domain;
		break;
	case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR:
		*value = profile->compute_major;
		break;
	case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR:
		*value = profile->compute_minor;
		break;
	default:
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	return (CUDA_SUCCESS);
}

static CUresult
fake_attribute(unsigned index, CUdevice_attribute attribute, int *value)
{
	if (!fake_valid(index) || value == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
#ifdef CUDA_NATIVE_TESTING
	if (attribute == CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH &&
	    getenv("CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE") != NULL)
		return (CUDA_ERROR_NOT_SUPPORTED);
#endif
	switch (attribute) {
	case CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK:
		*value = FAKE_MAX_THREADS_PER_BLOCK;
		break;
	case CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK:
		*value = FAKE_SHARED_BYTES_PER_BLOCK;
		break;
	case CU_DEVICE_ATTRIBUTE_WARP_SIZE:
		*value = FAKE_WARP_SIZE;
		break;
	case CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH:
		*value = 0;
		break;
	case CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN:
		*value = FAKE_SHARED_BYTES_OPTIN;
		break;
	case CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS:
	case CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS_USES_HOST_PAGE_TABLES:
		*value = cuda_fake_uses_host_pages();
		break;
	case CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED:
		*value = 1;
		break;
	default:
		return (fake_profile_attribute(selected[index], attribute, value));
	}
	return (CUDA_SUCCESS);
}


static CUresult
fake_pci(unsigned index, struct cuda_pci *id)
{
	const fake_profile *profile = selected[index];

	if (!cuda_pci_valid(profile->pci_domain, profile->pci_bus,
	    profile->pci_device, profile->pci_function))
		return (CUDA_ERROR_NOT_SUPPORTED);
	*id = (struct cuda_pci){ .domain = profile->pci_domain,
	    .bus = profile->pci_bus, .slot = profile->pci_device,
	    .function = profile->pci_function };
	return (CUDA_SUCCESS);
}

/* This provider is the synthetic kind: the registry hands it the profiles
 * named by CUDA_NATIVE_FAKE_PROFILE, and it applies them.  The provider
 * itself reads no environment variable, so the capability the library
 * reports and the selection the provider applies cannot drift apart. */
const cuda_provider cuda_fake_provider = {
	.backend = "fake",
	.kind = CUDA_PROVIDER_SYNTHETIC,
	.select = fake_select,
	.enumerate = fake_enumerate,
	.name = fake_name,
	.pci = fake_pci,
	.uuid = fake_uuid,
	.memory = fake_memory,
	.attribute = fake_attribute,
	.mem = &cuda_fake_mem_ops,
	.launch = &cuda_fake_launch_ops,
	.sync = &cuda_fake_sync_ops,
	.vmm = &cuda_fake_vmm_ops
};
