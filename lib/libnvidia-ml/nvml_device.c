/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * libnvidia-ml, the devices: the count, a handle by index or by PCI bus id,
 * the name and the brand.  A handle points into the state of the library and
 * is good until the last nvmlShutdown; a handle from before it is not checked
 * (the real library does not either).
 */
#include <string.h>

#include "nvml_internal.h"

/* The text of a bus id: domain, bus, device, function, in hexadecimal, as
 * "d:b:d.f".  Each number has one to eight digits. */
#define PCI_HEX_BASE 16u
#define PCI_FIELD_DIGITS_MAX 8u
#define HEX_LETTER_FIRST_VALUE 10
#define ASCII_CASE_BIT 0x20

/* The value of a hexadecimal digit, or -1 for another character. */
static int
hex_value(char c)
{
	if (c >= '0' && c <= '9')
		return (c - '0');
	c = (char)(c | ASCII_CASE_BIT);
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + HEX_LETTER_FIRST_VALUE);
	return (-1);
}

/* One hexadecimal field of at most PCI_FIELD_DIGITS_MAX digits followed by
 * the character END; the cursor moves past both.  0, or -1. */
static int
parse_field(const char **cursor, char end, uint64_t *value)
{
	const char *p = *cursor;
	unsigned digits = 0;
	uint64_t v = 0;

	while (hex_value(*p) >= 0 && digits < PCI_FIELD_DIGITS_MAX) {
		v = v * PCI_HEX_BASE + (uint64_t)hex_value(*p++);
		digits++;
	}
	if (digits == 0 || *p != end)
		return (-1);
	*value = v;
	*cursor = p + 1;
	return (0);
}

/* Time: O(length).  Space: O(1). */
int
nvml_parse_pci_bus_id(const char *text, struct nvml_pci_id *id)
{
	const char *p = text;

	if (parse_field(&p, ':', &id->domain) != 0 ||
	    parse_field(&p, ':', &id->bus) != 0 ||
	    parse_field(&p, '.', &id->device) != 0 ||
	    parse_field(&p, '\0', &id->function) != 0)
		return (-1);
	return (0);
}

/* The information of the device the handle names, or NULL. */
static const nvrm_device_info *
info_of(const struct nvml_nvrm_api *api, nvmlDevice_t device)
{
	return (device == NULL || device->device == NULL ? NULL :
	    api->device_info_get(device->device));
}

nvmlReturn_t
nvmlDeviceGetCount_v2(unsigned int *deviceCount)
{
	nvmlReturn_t result = NVML_SUCCESS;

	if (deviceCount == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0)
		result = NVML_ERROR_UNINITIALIZED;
	else
		*deviceCount = nvml_state.count;
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlDeviceGetHandleByIndex_v2(unsigned int index, nvmlDevice_t *device)
{
	nvmlReturn_t result = NVML_SUCCESS;

	if (device == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0)
		result = NVML_ERROR_UNINITIALIZED;
	else if (index >= nvml_state.count)
		result = NVML_ERROR_INVALID_ARGUMENT;
	else
		*device = &nvml_state.devices[index];
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

/* Does the device sit at the bus id? */
static int
device_at(const nvrm_device_info *info, const struct nvml_pci_id *id)
{
	return (NVRM_HAVE(info->pci_domain) && NVRM_HAVE(info->pci_bus) &&
	    NVRM_HAVE(info->pci_slot) && NVRM_HAVE(info->pci_function) &&
	    info->pci_domain.value == id->domain &&
	    info->pci_bus.value == id->bus &&
	    info->pci_slot.value == id->device &&
	    info->pci_function.value == id->function);
}

nvmlReturn_t
nvmlDeviceGetHandleByPciBusId_v2(const char *pciBusId, nvmlDevice_t *device)
{
	const struct nvml_nvrm_api *api;
	struct nvml_pci_id id;
	nvmlReturn_t result = NVML_ERROR_NOT_FOUND;
	unsigned i;

	if (pciBusId == NULL || device == NULL ||
	    nvml_parse_pci_bus_id(pciBusId, &id) != 0)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0) {
		result = NVML_ERROR_UNINITIALIZED;
	} else if ((result = nvml_nvrm_load(&api)) == NVML_SUCCESS) {
		result = NVML_ERROR_NOT_FOUND;
		for (i = 0; i < nvml_state.count; i++) {
			const nvrm_device_info *info =
			    info_of(api, &nvml_state.devices[i]);

			if (info != NULL && device_at(info, &id)) {
				*device = &nvml_state.devices[i];
				result = NVML_SUCCESS;
				break;
			}
		}
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlDeviceGetName(nvmlDevice_t device, char *name, unsigned int length)
{
	const struct nvml_nvrm_api *api;
	const nvrm_device_info *info;
	nvmlReturn_t result;

	if (device == NULL || name == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0) {
		result = NVML_ERROR_UNINITIALIZED;
	} else if ((result = nvml_nvrm_load(&api)) == NVML_SUCCESS) {
		info = info_of(api, device);
		result = info != NULL && NVRM_HAVE(info->device_name) ?
		    nvml_copy_string(info->device_name.value, name, length) :
		    NVML_ERROR_NOT_SUPPORTED;
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}

nvmlReturn_t
nvmlDeviceGetBrand(nvmlDevice_t device, nvmlBrandType_t *type)
{
	const struct nvml_nvrm_api *api;
	const nvrm_device_info *info;
	nvmlReturn_t result;

	if (device == NULL || type == NULL)
		return (NVML_ERROR_INVALID_ARGUMENT);
	pthread_mutex_lock(&nvml_state.lock);
	if (nvml_state.started == 0) {
		result = NVML_ERROR_UNINITIALIZED;
	} else if ((result = nvml_nvrm_load(&api)) == NVML_SUCCESS) {
		info = info_of(api, device);
		if (info == NULL)
			result = NVML_ERROR_NOT_SUPPORTED;
		else
			*type = nvml_brand_of_name(NVRM_HAVE(info->device_name) ?
			    info->device_name.value : NULL);
	}
	pthread_mutex_unlock(&nvml_state.lock);
	return (result);
}
