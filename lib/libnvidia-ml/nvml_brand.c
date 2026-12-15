/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The brand of a device, from its marketing name.  The table is read in
 * order and the first row whose words the name contains gives the brand, so a
 * more specific row stands before the row it contains ("TITAN RTX" before
 * "TITAN", "Quadro RTX" before "Quadro", "GeForce" before the "RTX " of
 * "GeForce RTX").  A name the table does not know is NVML_BRAND_UNKNOWN: the
 * library does not guess.
 */
#include <string.h>

#include "nvml_internal.h"

static const struct {
	const char *words;
	nvmlBrandType_t brand;
} nvml_brands[] = {
	{ "GeForce", NVML_BRAND_GEFORCE },
	{ "TITAN RTX", NVML_BRAND_TITAN_RTX },
	{ "TITAN", NVML_BRAND_TITAN },
	{ "Quadro RTX", NVML_BRAND_QUADRO_RTX },
	{ "Quadro", NVML_BRAND_QUADRO },
	{ "Tesla", NVML_BRAND_TESLA },
	{ "NVS", NVML_BRAND_NVS },
	{ "RTX PRO", NVML_BRAND_NVIDIA_RTX },
	{ "RTX A", NVML_BRAND_NVIDIA_RTX },
	{ "RTX ", NVML_BRAND_NVIDIA_RTX },
};

/* Time: O(rows x length of the name).  Space: O(1). */
nvmlBrandType_t
nvml_brand_of_name(const char *name)
{
	size_t i;

	if (name == NULL)
		return (NVML_BRAND_UNKNOWN);
	for (i = 0; i < sizeof(nvml_brands) / sizeof(nvml_brands[0]); i++)
		if (strstr(name, nvml_brands[i].words) != NULL)
			return (nvml_brands[i].brand);
	return (NVML_BRAND_UNKNOWN);
}
