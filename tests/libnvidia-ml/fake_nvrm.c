/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_nvrm.c - a stand-in libnvrm for the test of libnvidia-ml:
 * the calls the shim makes, over two devices whose names and bus ids the test
 * knows.  FAKE_NVRM_FAIL makes nvrm_enumerate fail; FAKE_NVRM_EMPTY makes it
 * find no GPU.
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvrm/nvrm_monitor.h>

#include "monitor_fixture.h"

struct nvrm_ctx {
	int unused;
};
struct nvrm_device {
	nvrm_device_info info;
};

#define FAKE_DEVICES 2u

static struct nvrm_ctx fake_ctx;
static struct nvrm_device fake_devices[FAKE_DEVICES];
static nvrm_version fake_driver;

/* Fill one device: its marketing name and its place on the bus. */
static void
fake_fill(struct nvrm_device *d, const char *name, uint64_t bus)
{
	memset(d, 0, sizeof(*d));
	snprintf(d->info.device_name.value, NVRM_STR_MAX, "%s", name);
	d->info.pci_domain.value = 0;
	d->info.pci_bus.value = bus;
	d->info.pci_slot.value = 0;
	d->info.pci_function.value = 0;
}

int
nvrm_enumerate(nvrm_ctx **ctxp, const nvrm_enum_opts *opts, char *err,
    size_t errlen)
{
	(void)opts;
	if (getenv("FAKE_NVRM_FAIL") != NULL) {
		snprintf(err, errlen, "fake: no driver");
		*ctxp = NULL;
		return (NVRM_E_OPEN);
	}
	fake_fill(&fake_devices[0], "NVIDIA GeForce RTX 5060 Ti", 0x01);
	fake_fill(&fake_devices[1], "NVIDIA RTX PRO 6000 Blackwell", 0x41);
	snprintf(fake_driver.string, sizeof(fake_driver.string), "580.119.02");
	fake_driver.available = 1;
	*ctxp = &fake_ctx;
	return (NVRM_OK);
}

void
nvrm_close(nvrm_ctx *ctx)
{
	(void)ctx;
}

unsigned
nvrm_device_count(const nvrm_ctx *ctx)
{
	(void)ctx;
	return (getenv("FAKE_NVRM_EMPTY") != NULL ? 0u : FAKE_DEVICES);
}

nvrm_device *
nvrm_device_get(const nvrm_ctx *ctx, unsigned index)
{
	(void)ctx;
	return (index < FAKE_DEVICES ? &fake_devices[index] : NULL);
}

const nvrm_device_info *
nvrm_device_info_get(const nvrm_device *dev)
{
	return (&dev->info);
}

const nvrm_version *
nvrm_driver_version(const nvrm_ctx *ctx)
{
	(void)ctx;
	return (&fake_driver);
}

int
nvrm_monitor_query(const nvrm_device *dev, nvrm_monitor_stats *out)
{
	const bool available = dev == &fake_devices[0];

	if (getenv("FAKE_NVRM_MONITOR_NOTSUP") != NULL)
		return (NVRM_E_NOTSUP);
	if (getenv("FAKE_NVRM_MONITOR_FAIL") != NULL)
		return (NVRM_E_IO);
	if (getenv("FAKE_NVRM_MONITOR_DENIED") != NULL)
		return (NVRM_E_DENIED);
	if (getenv("FAKE_NVRM_MONITOR_LOST") != NULL)
		return (NVRM_E_LOST);
	*out = (nvrm_monitor_stats){
		.utilization = {
			[NVRM_ENGINE_GRAPHICS] = {
				.value = FIXTURE_GPU_BUSY,
				.reason = available ? NVRM_R_NONE : NVRM_R_NO_SAMPLE,
			},
			[NVRM_ENGINE_MEMORY] = {
				.value = FIXTURE_MEMORY_BUSY,
			},
			[NVRM_ENGINE_VIDEO_ENCODER] = {
				.value = FIXTURE_ENCODER_BUSY,
				.reason = available ? NVRM_R_NONE : NVRM_R_NO_SAMPLE,
			},
			[NVRM_ENGINE_VIDEO_DECODER] = {
				.value = FIXTURE_DECODER_BUSY,
				.reason = available ? NVRM_R_NONE : NVRM_R_NO_SAMPLE,
			},
		},
		.memory_total = { .value = FIXTURE_MEMORY_TOTAL },
		.memory_free = { .value = FIXTURE_MEMORY_FREE },
		.memory_used = {
			.value = FIXTURE_MEMORY_USED,
			.reason = available ? NVRM_R_NONE : NVRM_R_RM_UNSUPPORTED,
		},
		.pstate = {
			.value = FIXTURE_PSTATE,
			.reason = available ? NVRM_R_NONE : NVRM_R_RM_FAILED,
		},
		.clock_sm = { .reason = NVRM_R_NO_CONTROL },
		.clock_memory = { .reason = NVRM_R_NO_CONTROL },
		/* The driver has no video clock either: a zero here would be a
		 * value, and NVRM_R_NONE means a value is there. */
		.clock_video = { .reason = NVRM_R_NO_CONTROL },
		.temperature_gpu = { .reason = NVRM_R_NO_CONTROL },
		.power_draw = { .reason = NVRM_R_NO_CONTROL },
		.power_limit = { .reason = NVRM_R_NO_CONTROL },
	};
	if (getenv("FAKE_NVRM_MONITOR_MALFORMED") != NULL)
		out->utilization[NVRM_ENGINE_VIDEO_ENCODER].value =
		    out->utilization[NVRM_ENGINE_VIDEO_DECODER].value =
		    out->utilization[NVRM_ENGINE_GRAPHICS].value =
		    FIXTURE_INVALID_PERCENT;
	if (getenv("FAKE_NVRM_MONITOR_FULL") != NULL) {
		out->power_draw = (nvrm_u64){ .value = available ?
		    FIXTURE_POWER_DRAW_MW : FIXTURE_POWER_TOO_WIDE };
		out->power_limit = (nvrm_u64){ .value = FIXTURE_POWER_LIMIT_MW };
		out->temperature_gpu = (nvrm_u64){ .value = FIXTURE_TEMPERATURE_C };
		out->clock_sm = (nvrm_u64){ .value = FIXTURE_CLOCK_SM_MHZ };
		out->clock_memory = (nvrm_u64){ .value = FIXTURE_CLOCK_MEMORY_MHZ };
		out->clock_video = (nvrm_u64){ .value = FIXTURE_CLOCK_VIDEO_MHZ };
	}
	if (getenv("FAKE_NVRM_PSTATE_BIG") != NULL)
		out->pstate = (nvrm_u64){ .value = FIXTURE_PSTATE_TOO_BIG };
	return (NVRM_OK);
}
