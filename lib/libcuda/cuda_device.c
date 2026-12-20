/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * PCI identity and peer capabilities of visible devices.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_pci.h"

/* PCI domain:bus:slot.function and the terminating byte. */
#define PCI_TEXT_SIZE sizeof("0000:00:00.0")
/* PCI configuration address fields, in hexadecimal digits. */
enum { DOMAIN_DIGITS = 4, BUS_DIGITS = 2, SLOT_DIGITS = 2,
    FUNCTION_DIGITS = 1, HEX_RADIX = 16, HEX_ALPHA = 10 };

static bool
field(const char **text, unsigned width, unsigned *out)
{
	unsigned n = 0, digits = 0, digit;
	const char *p = *text;

	while (digits < width) {
		if (*p >= '0' && *p <= '9')
			digit = *p - '0';
		else if (*p >= 'a' && *p <= 'f')
			digit = *p - 'a' + HEX_ALPHA;
		else if (*p >= 'A' && *p <= 'F')
			digit = *p - 'A' + HEX_ALPHA;
		else
			break;
		n = n * HEX_RADIX + digit;
		digits++;
		p++;
	}
	*out = n;
	*text = p;
	return (digits != 0);
}

static bool
parse_pci(const char *p, struct cuda_pci *id)
{
	const char *colon = strchr(p, ':');

	if (colon == NULL)
		return (false);
	if (strchr(colon + 1, ':') != NULL &&
	    (!field(&p, DOMAIN_DIGITS, &id->domain) || *p++ != ':'))
		return (false);
	if (!field(&p, BUS_DIGITS, &id->bus) || *p++ != ':' ||
	    !field(&p, SLOT_DIGITS, &id->slot) || id->slot > CUDA_PCI_SLOT_MAX)
		return (false);
	if (*p == '.') {
		p++;
		if (!field(&p, FUNCTION_DIGITS, &id->function) ||
		    id->function > CUDA_PCI_FUNCTION_MAX)
			return (false);
	}
	return (*p == '\0');
}

static CUresult
identity(CUdevice ordinal, struct cuda_pci *id)
{
	cuda_device *device = cuda_registry_get(ordinal);

	if (device == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	if (device->provider->pci == NULL)
		return (CUDA_ERROR_NOT_SUPPORTED);
	return (device->provider->pci(device->physical_index, id));
}

CUresult
cuDeviceGetPCIBusId(char *text, int len, CUdevice dev)
{
	struct cuda_pci id;
	CUresult result;

	if (text == NULL || len < (int)PCI_TEXT_SIZE)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	result = identity(dev, &id);
	if (result != CUDA_SUCCESS)
		return (result);
	snprintf(text, PCI_TEXT_SIZE, "%04x:%02x:%02x.%x", id.domain, id.bus,
	    id.slot, id.function);
	return (CUDA_SUCCESS);
}

CUresult
cuDeviceGetByPCIBusId(CUdevice *device, const char *text)
{
	struct cuda_pci want = { 0 }, id;
	CUresult result;
	bool compared = false;
	unsigned i;

	if (device == NULL || text == NULL || !parse_pci(text, &want))
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	/* Time: O(visible devices). Space: O(1). */
	for (i = 0; i < cuda_registry_count(); i++) {
		result = identity(i, &id);
		if (result == CUDA_ERROR_NOT_SUPPORTED)
			continue;
		if (result != CUDA_SUCCESS)
			return (result);
		compared = true;
		if (id.domain == want.domain && id.bus == want.bus &&
		    id.slot == want.slot && id.function == want.function) {
			*device = i;
			return (CUDA_SUCCESS);
		}
	}
	return (compared || cuda_registry_count() == 0 ?
	    CUDA_ERROR_INVALID_DEVICE : CUDA_ERROR_NOT_SUPPORTED);
}

/* Neither provider can map a peer allocation. All links consequently
 * have the same relative performance and no peer memory capabilities. */
enum { PEER_UNAVAILABLE = 0, PEER_EQUAL_RANK = 0 };

CUresult
cuDeviceCanAccessPeer(int *value, CUdevice src, CUdevice dst)
{
	CUresult result;

	if (value == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_registry_get(src) == NULL || cuda_registry_get(dst) == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	*value = PEER_UNAVAILABLE;
	return (CUDA_SUCCESS);
}

CUresult
cuDeviceGetP2PAttribute(int *value, CUdevice_P2PAttribute attr,
    CUdevice src, CUdevice dst)
{
	int access;
	CUresult result;

	if (value == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuDeviceCanAccessPeer(&access, src, dst);
	if (result != CUDA_SUCCESS)
		return (result);
	if (src == dst)
		return (CUDA_ERROR_INVALID_DEVICE);
	switch (attr) {
	case CU_DEVICE_P2P_ATTRIBUTE_PERFORMANCE_RANK:
		*value = PEER_EQUAL_RANK;
		break;
	case CU_DEVICE_P2P_ATTRIBUTE_ACCESS_SUPPORTED:
	case CU_DEVICE_P2P_ATTRIBUTE_NATIVE_ATOMIC_SUPPORTED:
	case CU_DEVICE_P2P_ATTRIBUTE_CUDA_ARRAY_ACCESS_SUPPORTED:
	case CU_DEVICE_P2P_ATTRIBUTE_ONLY_PARTIAL_NATIVE_ATOMIC_SUPPORTED:
		*value = access;
		break;
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (CUDA_SUCCESS);
}

/* The graph executor stores its snapshots in host memory. Copy and fill
 * actions refer to caller allocations. Neither is a graph-owned device
 * allocation, so there are no device pages to trim or high marks to keep. */
static CUresult
graph_device(CUdevice device)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_registry_get(device) == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	return (CUDA_SUCCESS);
}

CUresult
cuDeviceGetGraphMemAttribute(CUdevice device, CUgraphMem_attribute attr,
    void *value)
{
	CUresult result = graph_device(device);
	const cuuint64_t bytes = 0;

	if (result != CUDA_SUCCESS)
		return (result);
	if (value == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	switch (attr) {
	case CU_GRAPH_MEM_ATTR_USED_MEM_CURRENT:
	case CU_GRAPH_MEM_ATTR_USED_MEM_HIGH:
	case CU_GRAPH_MEM_ATTR_RESERVED_MEM_CURRENT:
	case CU_GRAPH_MEM_ATTR_RESERVED_MEM_HIGH:
		memcpy(value, &bytes, sizeof(bytes));
		return (CUDA_SUCCESS);
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
}

CUresult
cuDeviceSetGraphMemAttribute(CUdevice device, CUgraphMem_attribute attr,
    void *value)
{
	CUresult result = graph_device(device);
	cuuint64_t bytes;

	if (result != CUDA_SUCCESS)
		return (result);
	if (value == NULL || (attr != CU_GRAPH_MEM_ATTR_USED_MEM_HIGH &&
	    attr != CU_GRAPH_MEM_ATTR_RESERVED_MEM_HIGH))
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy(&bytes, value, sizeof(bytes));
	return (bytes == 0 ? CUDA_SUCCESS : CUDA_ERROR_INVALID_VALUE);
}

CUresult
cuDeviceGraphMemTrim(CUdevice device)
{
	return (graph_device(device));
}
