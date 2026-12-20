/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_nvrm.c - a stand-in libnvrm for the test of libnvidia-ml (Track #2433):
 * the calls the shim makes, over two devices whose names and bus ids the test
 * knows.  FAKE_NVRM_FAIL makes nvrm_enumerate fail; FAKE_NVRM_EMPTY makes it
 * find no GPU.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvrm/nvrm.h>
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

#ifndef FAKE_NVRM_NO_MONITOR
int
nvrm_monitor_query(const nvrm_device *dev, nvrm_monitor_stats *stats)
{
	const char *mode = getenv("FAKE_NVRM_MONITOR");

	if (dev != &fake_devices[0] ||
	    (mode != NULL && strcmp(mode, "unsupported") == 0))
		return (NVRM_E_NOTSUP);
	if (mode != NULL && strcmp(mode, "denied") == 0)
		return (NVRM_E_DENIED);
	if (mode != NULL && strcmp(mode, "lost") == 0)
		return (NVRM_E_LOST);
	if (mode != NULL && strcmp(mode, "failed") == 0)
		return (NVRM_E_IO);
	*stats = (nvrm_monitor_stats) {
		.memory_total = { .value = FIXTURE_TOTAL_BYTES },
		.memory_free = { .value = FIXTURE_FREE_BYTES },
		.memory_used = { .value = FIXTURE_TOTAL_BYTES - FIXTURE_FREE_BYTES },
		.utilization = {
			[NVRM_ENGINE_GRAPHICS] = { .value = FIXTURE_GPU_PERCENT },
			[NVRM_ENGINE_MEMORY] = { .value = FIXTURE_MEMORY_PERCENT },
		},
	};
	if (mode != NULL && strcmp(mode, "missing") == 0) {
		stats->memory_used.reason = NVRM_R_NO_CONTROL;
		stats->utilization[NVRM_ENGINE_MEMORY].reason = NVRM_R_NO_SAMPLE;
	}
	if (mode != NULL && strcmp(mode, "malformed") == 0)
		stats->utilization[NVRM_ENGINE_GRAPHICS].value = FIXTURE_INVALID_PERCENT;
	return (NVRM_OK);
}
#endif
