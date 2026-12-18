/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_DEVICE_INTERNAL_H_
#define CUDA_NATIVE_DEVICE_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include <cuda.h>

typedef struct cuda_pci_location {
	uint64_t domain;
	uint64_t bus;
	uint64_t slot;
	uint64_t function;
} cuda_pci_location;

/* The kind of a provider.  The kind is the one fact about a provider: it
 * decides whether the provider takes the fake profiles named by
 * CUDA_NATIVE_FAKE_PROFILE, and only the synthetic kind applies them. */
enum cuda_provider_kind {
	/* A provider of synthetic devices, driven by the fake profiles. */
	CUDA_PROVIDER_SYNTHETIC,
	/* A provider of real devices: it discovers them through the
	 * resource manager and opens no device of its own. */
	CUDA_PROVIDER_NATIVE
};

struct cuda_device_ops {
	const char *backend;
	/* The kind of the provider: it is the one fact about a provider.
	 * The registry applies the profile selection under this kind, and
	 * the library reports the capability from it, so the capability and
	 * the handling cannot disagree. */
	enum cuda_provider_kind kind;
	/* The provider applies the profile selection the registry hands it:
	 * the comma-separated list of profile names, or null when the
	 * environment names none.  A provider that takes no profile has no
	 * selection call. */
	CUresult (*select)(const char *list);
	CUresult (*enumerate)(unsigned *count);
	CUresult (*name)(unsigned index, char *name, int len);
	CUresult (*uuid)(unsigned index, CUuuid *uuid);
	CUresult (*memory)(unsigned index, size_t *bytes);
	CUresult (*attribute)(unsigned index, CUdevice_attribute attribute,
	    int *value);
	CUresult (*pci_location)(unsigned index, cuda_pci_location *location);
	/* The memory backend of the provider, or null when it has none. */
	const struct cuda_mem_ops *mem;
	/* The launch backend of the provider, or null when it has none. */
	const struct cuda_launch_ops *launch;
	/* The stream and event backend of the provider, or null when it has
	 * none (cuda_sync_internal.h). */
	const struct cuda_sync_ops *sync;
	/* The virtual memory backend of the provider, or null when it has
	 * none (cuda_vmm_internal.h). */
	const struct cuda_vmm_ops *vmm;
};

typedef struct cuda_device_ops cuda_provider;

#endif
