/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the device information: what the resource manager says
 * about each GPU (name, UUID, memory, attributes) and the enumeration of the
 * devices.
 */
#include <sys/types.h>
#include <sys/sysctl.h>

#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_pci.h"

#include "cuda_kernel_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"

/* What the provider holds after the enumeration. */
struct cuda_nvrm_device_state cuda_nvrm_state;

/* The device information of one GPU, or null. */
const nvrm_device_info *
cuda_nvrm_device_info(unsigned index)
{
	if (index >= cuda_nvrm_state.count ||
	    cuda_nvrm_state.device[index] == NULL)
		return (NULL);
	return (cuda_nvrm_calls.device_info_get(cuda_nvrm_state.device[index]));
}

/* The value of one hex digit, or -1. */
static int
hex_value(char c)
{
	if (c >= '0' && c <= '9')
		return (c - '0');
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (c - 'A' + 10);
	return (-1);
}

/* The RM reports the UUID as text: "GPU-" and 32 hex digits in the eight
 * groups of the canonical form. */
static int
uuid_parse(const char *text, char bytes[16])
{
	const char *p = text;
	unsigned i;

	if (text == NULL || strncmp(text, "GPU-", 4) != 0)
		return (-1);
	p = text + 4;
	for (i = 0; i < 16; i++) {
		int high, low;

		high = hex_value(p[0]);
		low = hex_value(p[1]);
		if (high < 0 || low < 0)
			return (-1);
		bytes[i] = (char)(high * 16 + low);
		p += 2;
		if (i != 15 && *p == '-')
			p++;
	}
	return (*p == '\0' ? 0 : -1);
}

/* The index of a capability, by its stable name: the library owns the
 * order of the table, the name is the contract. */
static int
nvrm_capability_index(const char *name)
{
	unsigned i;

	for (i = 0; i < NVRM_NCAPS; i++) {
		const char *candidate = cuda_nvrm_calls.cap_name(i);

		if (candidate != NULL && strcmp(candidate, name) == 0)
			return ((int)i);
	}
	return (-1);
}

CUresult
cuda_nvrm_provider_enumerate(unsigned *count)
{
	char error[256];
	unsigned i, reported;
	int rc;

	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_ready() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	if (cuda_nvrm_state.ctx == NULL) {
		error[0] = '\0';
		rc = cuda_nvrm_calls.enumerate(&cuda_nvrm_state.ctx, NULL,
		    error, sizeof(error));
		if (rc != NVRM_OK) {
			/* The driver is not there, or the library could
			 * not talk to it.  The provider has no device, and
			 * it says so instead of pretending it has one. */
			cuda_nvrm_result(rc, error);
			return (CUDA_ERROR_NOT_SUPPORTED);
		}
	}
	reported = cuda_nvrm_calls.device_count(cuda_nvrm_state.ctx);
	if (reported > NVRM_MAX_GPUS) {
		/* The count is checked before it is kept: the device lookups
		 * trust the kept count, so a refused enumeration keeps none. */
		cuda_nvrm_state.count = 0;
		cuda_reason_set("the resource manager reported more devices "
		    "than the provider can hold");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	cuda_nvrm_state.count = reported;
	for (i = 0; i < cuda_nvrm_state.count; i++)
		cuda_nvrm_state.device[i] = cuda_nvrm_calls.device_get(
		    cuda_nvrm_state.ctx, i);
	*count = cuda_nvrm_state.count;
	return (CUDA_SUCCESS);
}

CUresult
cuda_nvrm_provider_name(unsigned index, char *name, int len)
{
	const nvrm_device_info *info;
	char text[256];
	unsigned i;
	int used;

	if (name == NULL || len <= 0)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_ready() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	info = cuda_nvrm_device_info(index);
	if (info == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (NVRM_HAVE(info->device_name) && info->device_name.value[0] != '\0') {
		(void)strlcpy(name, info->device_name.value, (size_t)len);
		return (CUDA_SUCCESS);
	}
	/* Fall back to the family and board decorators. */
	used = snprintf(text, sizeof(text), "NVIDIA %s",
	    NVRM_HAVE(info->family) ? info->family.value : "GPU");
	if (used < 0)
		return (CUDA_ERROR_UNKNOWN);
	for (i = 0; i < info->ndecorators; i++) {
		if ((size_t)used >= sizeof(text))
			break;
		used += snprintf(text + used, sizeof(text) - used, " %s",
		    info->decorators[i]);
	}
	if (snprintf(name, (size_t)len, "%s", text) < 0)
		return (CUDA_ERROR_UNKNOWN);
	return (CUDA_SUCCESS);
}

CUresult
cuda_nvrm_provider_pci(unsigned index, struct cuda_pci *id)
{
	const nvrm_device_info *info = cuda_nvrm_device_info(index);

	if (info == NULL || !NVRM_HAVE(info->pci_domain) ||
	    !NVRM_HAVE(info->pci_bus) || !NVRM_HAVE(info->pci_slot) ||
	    !NVRM_HAVE(info->pci_function) ||
	    !cuda_pci_valid(info->pci_domain.value, info->pci_bus.value,
	    info->pci_slot.value, info->pci_function.value))
		return (CUDA_ERROR_NOT_SUPPORTED);
	*id = (struct cuda_pci){ .domain = info->pci_domain.value,
	    .bus = info->pci_bus.value, .slot = info->pci_slot.value,
	    .function = info->pci_function.value };
	return (CUDA_SUCCESS);
}

CUresult
cuda_nvrm_provider_uuid(unsigned index, CUuuid *uuid)
{
	const nvrm_device_info *info;

	if (uuid == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_ready() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	info = cuda_nvrm_device_info(index);
	if (info == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (!NVRM_HAVE(info->uuid)) {
		cuda_reason_set("the resource manager did not report the UUID "
		    "of this device");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	if (uuid_parse(info->uuid.value, uuid->bytes) != 0) {
		cuda_reason_set("the UUID the resource manager reported is not "
		    "in the canonical form");
		return (CUDA_ERROR_UNKNOWN);
	}
	return (CUDA_SUCCESS);
}

CUresult
cuda_nvrm_provider_memory(unsigned index, size_t *bytes)
{
	const nvrm_device_info *info;

	if (bytes == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_ready() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	info = cuda_nvrm_device_info(index);
	if (info == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	return (cuda_nvrm_memory_bytes(info, 0, NULL, bytes));
}

/* FreeBSD VM counts managed DRAM pages. Free pages already exclude live
 * allocations by all clients. CUDA for Tegra, section 3.3, excludes swap. */
static CUresult
shared_memory_bytes(size_t *available, size_t *total)
{
	unsigned pages = 0;
	uint32_t free_pages = 0;
	size_t len = sizeof(pages), page_size = (size_t)getpagesize();

	if (sysctlbyname("vm.stats.vm.v_page_count", &pages, &len, NULL, 0)
	    != 0 || len != sizeof(pages) || pages == 0 ||
	    pages > SIZE_MAX / page_size)
		goto unavailable;
	if (available != NULL) {
		len = sizeof(free_pages);
		if (sysctlbyname("vm.stats.vm.v_free_count", &free_pages, &len,
		    NULL, 0) != 0 || len != sizeof(free_pages) || free_pages > pages)
			goto unavailable;
		*available = free_pages * page_size;
	}
	*total = pages * page_size;
	return (CUDA_SUCCESS);
unavailable:
	cuda_reason_set("FreeBSD did not report usable shared memory counts");
	return (CUDA_ERROR_NOT_SUPPORTED);
}

CUresult
cuda_nvrm_memory_bytes(const nvrm_device_info *info, size_t used,
    size_t *available, size_t *total)
{
	int soc;

	if (info == NULL || !NVRM_HAVE(info->vram_size)) {
		cuda_reason_set("the resource manager did not report the size "
		    "of the video memory of this device");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	if (info->vram_size.value == 0) {
		soc = nvrm_capability_index("soc");
		if (soc >= 0 && NVRM_HAVE(info->caps[soc]) &&
		    info->caps[soc].value != 0)
			return (shared_memory_bytes(available, total));
	}
	*total = (size_t)info->vram_size.value;
	if (available != NULL)
		*available = used < *total ? *total - used : 0;
	return (CUDA_SUCCESS);
}

/* Attributes supplied directly by the native device information. */
static const nvrm_u64 *
nvrm_attribute_field(const nvrm_device_info *info, CUdevice_attribute attribute)
{
	switch (attribute) {
	case CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK:
		return (&info->max_smem_per_wg);
	case CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT:
		return (&info->sm_count);
	case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR:
		return (&info->compute_capability_major);
	case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR:
		return (&info->compute_capability_minor);
	case CU_DEVICE_ATTRIBUTE_PCI_BUS_ID:
		return (&info->pci_bus);
	case CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID:
		return (&info->pci_slot);
	case CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID:
		return (&info->pci_domain);
	default:
		return (NULL);
	}
}

CUresult
cuda_nvrm_provider_attribute(unsigned index, CUdevice_attribute attribute,
    int *value)
{
	const nvrm_device_info *info;
	const nvrm_u64 *source;
	uint64_t number;
	int soc;

	if (value == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_ready() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	info = cuda_nvrm_device_info(index);
	if (info == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	switch (attribute) {
	case CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK:
		*value = NVRM_COMPUTE_MAX_THREADS;
		return (CUDA_SUCCESS);
	case CU_DEVICE_ATTRIBUTE_WARP_SIZE:
		*value = CUDA_WARP_SIZE;
		return (CUDA_SUCCESS);
	case CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH:
		/* The native launch path does not support cooperative grids. */
		*value = false;
		return (CUDA_SUCCESS);
	case CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED:
		*value = cuda_nvrm_vmm_page_supported(&info->page_sizes);
		return (CUDA_SUCCESS);
	case CU_DEVICE_ATTRIBUTE_INTEGRATED:
		/* A GPU that is part of a system on a chip. */
		soc = nvrm_capability_index("soc");
		if (soc < 0) {
			cuda_reason_set("the native library does not name the "
			    "capability of a system on a chip");
			return (CUDA_ERROR_NOT_SUPPORTED);
		}
		source = &info->caps[soc];
		break;
	default:
		source = nvrm_attribute_field(info, attribute);
		if (source == NULL) {
			cuda_reason_set("the resource manager does not report this "
			    "attribute");
			return (CUDA_ERROR_NOT_SUPPORTED);
		}
		break;
	}
	if (!NVRM_HAVE(*source)) {
		cuda_reason_set("the resource manager did not report this "
		    "attribute of this device");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	number = source->value;
	if (attribute == CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK &&
	    number > CUDA_DEFAULT_MAX_SHARED)
		number = CUDA_DEFAULT_MAX_SHARED;
	*value = (int)number;
	return (CUDA_SUCCESS);
}
