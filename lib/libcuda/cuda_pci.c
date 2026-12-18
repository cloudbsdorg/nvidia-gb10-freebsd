/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>

#include "cuda_internal.h"

enum {
	/* The canonical CUDA PCI address includes a terminating NUL. */
	PCI_ID_BYTES = sizeof("dddd:bb:dd.f"),
	PCI_HEX_BASE = 16,
	/* PCI segment group and conventional BDF field limits. */
	PCI_DOMAIN_MAX = UINT16_MAX,
	PCI_BUS_MAX = UINT8_MAX,
	PCI_SLOT_MAX = 0x1f,
	PCI_FUNCTION_MAX = 7,
};

static bool
pci_location_valid(const cuda_pci_location *location)
{
	return (location->domain <= PCI_DOMAIN_MAX &&
	    location->bus <= PCI_BUS_MAX && location->slot <= PCI_SLOT_MAX &&
	    location->function <= PCI_FUNCTION_MAX);
}

static bool
pci_field(const char **text, uint64_t *field)
{
	static const char lower[] = "0123456789abcdef";
	static const char upper[] = "0123456789ABCDEF";
	const char *start = *text;
	const char *p = start;
	unsigned digit;
	uint64_t value = 0;

	for (; *p != '\0'; p++) {
		for (digit = 0; digit < PCI_HEX_BASE; digit++)
			if (*p == lower[digit] || *p == upper[digit])
				break;
		if (digit == PCI_HEX_BASE)
			break;
		value = value * PCI_HEX_BASE + digit;
		if (value > PCI_DOMAIN_MAX)
			return (false);
	}
	*text = p;
	*field = value;
	return (p != start);
}

static bool
pci_parse(const char *text, cuda_pci_location *location)
{
	uint64_t first, second;

	if (!pci_field(&text, &first) || *text++ != ':' ||
	    !pci_field(&text, &second))
		return (false);
	/* The short forms use the default PCI domain or function. */
	*location = (cuda_pci_location){ .bus = first, .slot = second };
	if (*text == ':') {
		text++;
		location->domain = first;
		location->bus = second;
		if (!pci_field(&text, &location->slot))
			return (false);
	} else if (*text != '.') {
		return (false);
	}
	if (*text == '.') {
		text++;
		if (!pci_field(&text, &location->function))
			return (false);
	}
	return (*text == '\0' && pci_location_valid(location));
}

static CUresult
pci_location_get(const cuda_device *device, cuda_pci_location *location)
{
	CUresult result;

	result = device->provider->pci_location(device->physical_index,
	    location);
	if (result != CUDA_SUCCESS)
		return (result);
	if (!pci_location_valid(location)) {
		cuda_reason_set("the provider reported an invalid PCI location");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	return (CUDA_SUCCESS);
}

CUresult
cuDeviceGetByPCIBusId(CUdevice *dev, const char *pciBusId)
{
	cuda_pci_location requested, actual;
	CUresult result;

	if (dev == NULL || pciBusId == NULL || !pci_parse(pciBusId, &requested)) {
		cuda_reason_set("the PCI query needs an output and a valid PCI address");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	for (unsigned ordinal = 0; ordinal < cuda_registry_count(); ordinal++) {
		const cuda_device *device = cuda_registry_get((CUdevice)ordinal);

		if (pci_location_get(device, &actual) != CUDA_SUCCESS)
			continue;
		if (actual.domain == requested.domain && actual.bus == requested.bus &&
		    actual.slot == requested.slot && actual.function == requested.function) {
			*dev = (CUdevice)ordinal;
			return (CUDA_SUCCESS);
		}
	}
	cuda_reason_set("no visible device has that PCI location");
	return (CUDA_ERROR_INVALID_DEVICE);
}

CUresult
cuDeviceGetPCIBusId(char *pciBusId, int len, CUdevice dev)
{
	const cuda_device *device;
	cuda_pci_location location;
	CUresult result;

	if (pciBusId == NULL || len < PCI_ID_BYTES) {
		cuda_reason_set("the PCI address output needs space for the complete address");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	device = cuda_registry_get(dev);
	if (device == NULL) {
		cuda_reason_set("the device ordinal is not visible");
		return (CUDA_ERROR_INVALID_DEVICE);
	}
	result = pci_location_get(device, &location);
	if (result != CUDA_SUCCESS)
		return (result);
	(void)snprintf(pciBusId, (size_t)len, "%04" PRIx64 ":%02" PRIx64
	    ":%02" PRIx64 ".%" PRIx64, location.domain, location.bus,
	    location.slot, location.function);
	return (CUDA_SUCCESS);
}
