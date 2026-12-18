/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stddef.h>
#include <stdint.h>

#include "monitor_fixture.h"
#include "nvml_test.h"

/* These signatures describe btop's ABI independently of the shim header. */
struct btop_utilization {
	unsigned int gpu, memory;
};
struct btop_memory {
	unsigned long long total, free, used;
};

enum {
	BTOP_CLOCK_GRAPHICS = 0,
	BTOP_CLOCK_MEM = 2,
	BTOP_TEMPERATURE_GPU = 0,
	BTOP_TEMPERATURE_THRESHOLD_SHUTDOWN = 0,
	BTOP_PCIE_TX = 0,
	BTOP_PCIE_RX = 1,
	BTOP_CLOCK_VIDEO = 3,
	/* past every enumeration of the public reference */
	BTOP_UNKNOWN_SELECTOR = 99,
};

typedef nvmlReturn_t (*uint_fn)(nvmlDevice_t, unsigned int *);
typedef nvmlReturn_t (*selector_fn)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*util_fn)(nvmlDevice_t, struct btop_utilization *);
typedef nvmlReturn_t (*memory_fn)(nvmlDevice_t, struct btop_memory *);
typedef nvmlReturn_t (*pstate_fn)(nvmlDevice_t, int *);
typedef nvmlReturn_t (*video_fn)(nvmlDevice_t, unsigned int *, unsigned int *);

#define CHECK_MONITOR(call, expected) check((call) == (expected), #call)

void
check_unsupported(nvmlDevice_t device, nvmlDevice_t bad)
{
	uint_fn draw = CALL(uint_fn, "nvmlDeviceGetPowerUsage");
	uint_fn limit = CALL(uint_fn, "nvmlDeviceGetPowerManagementLimit");
	selector_fn clock = CALL(selector_fn, "nvmlDeviceGetClockInfo");
	selector_fn temp = CALL(selector_fn, "nvmlDeviceGetTemperature");
	selector_fn threshold = CALL(selector_fn, "nvmlDeviceGetTemperatureThreshold");
	selector_fn pcie = CALL(selector_fn, "nvmlDeviceGetPcieThroughput");
	unsigned int value = 1;

	if (draw != NULL) {
		CHECK_MONITOR(draw(device, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(draw(device, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(draw(bad, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (limit != NULL) {
		CHECK_MONITOR(limit(device, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(limit(device, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(limit(bad, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (clock != NULL) {
		CHECK_MONITOR(clock(device, BTOP_CLOCK_GRAPHICS, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(clock(device, BTOP_CLOCK_MEM, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(clock(device, BTOP_CLOCK_VIDEO, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(clock(device, BTOP_CLOCK_MEM, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(clock(bad, BTOP_CLOCK_MEM, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (temp != NULL) {
		CHECK_MONITOR(temp(device, BTOP_TEMPERATURE_GPU, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(temp(device, BTOP_TEMPERATURE_GPU, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(temp(bad, BTOP_TEMPERATURE_GPU, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (threshold != NULL) {
		CHECK_MONITOR(threshold(device, BTOP_TEMPERATURE_THRESHOLD_SHUTDOWN, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(threshold(device, BTOP_TEMPERATURE_THRESHOLD_SHUTDOWN, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(threshold(bad, BTOP_TEMPERATURE_THRESHOLD_SHUTDOWN, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (pcie != NULL) {
		CHECK_MONITOR(pcie(device, BTOP_PCIE_TX, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(pcie(device, BTOP_PCIE_RX, &value), NVML_ERROR_NOT_SUPPORTED);
		CHECK_MONITOR(pcie(device, BTOP_PCIE_TX, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(pcie(bad, BTOP_PCIE_RX, &value), NVML_ERROR_INVALID_ARGUMENT);
	}
	check(value == 1, "unsupported calls preserve the output");
}

void
check_monitor_arguments(nvmlDevice_t device, nvmlDevice_t bad)
{
	util_fn util = CALL(util_fn, "nvmlDeviceGetUtilizationRates");
	memory_fn memory = CALL(memory_fn, "nvmlDeviceGetMemoryInfo");
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	video_fn encoder = CALL(video_fn, "nvmlDeviceGetEncoderUtilization");
	video_fn decoder = CALL(video_fn, "nvmlDeviceGetDecoderUtilization");
	struct btop_utilization rates;
	struct btop_memory mem;
	unsigned int percent, period;
	int state;

	if (util != NULL) {
		CHECK_MONITOR(util(device, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(util(bad, &rates), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (memory != NULL) {
		CHECK_MONITOR(memory(device, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(memory(bad, &mem), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (pstate != NULL) {
		CHECK_MONITOR(pstate(device, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(pstate(bad, &state), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (encoder != NULL) {
		CHECK_MONITOR(encoder(device, NULL, &period), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(encoder(device, &percent, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(encoder(bad, &percent, &period), NVML_ERROR_INVALID_ARGUMENT);
	}
	if (decoder != NULL) {
		CHECK_MONITOR(decoder(device, NULL, &period), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(decoder(device, &percent, NULL), NVML_ERROR_INVALID_ARGUMENT);
		CHECK_MONITOR(decoder(bad, &percent, &period), NVML_ERROR_INVALID_ARGUMENT);
	}
}


/* The monitor provides a percentage but has no sampling-period field. */
#define UNKNOWN_SAMPLE_PERIOD 0u

/* One call of the monitor, and the same call on a device it cannot serve:
 * the value of the first, the reason of the second, and the output of the
 * first left as it was. */
static void
check_utilization(nvmlDevice_t device, nvmlDevice_t unavailable)
{
	util_fn util = CALL(util_fn, "nvmlDeviceGetUtilizationRates");
	struct btop_utilization rates = { 0 };

	if (util == NULL)
		return;
	check(util(device, &rates) == NVML_SUCCESS &&
	    rates.gpu == FIXTURE_GPU_BUSY && rates.memory == FIXTURE_MEMORY_BUSY,
	    "utilization uses graphics and memory engine values");
	CHECK_MONITOR(util(unavailable, &rates), NVML_ERROR_NO_DATA);
	check(rates.gpu == FIXTURE_GPU_BUSY && rates.memory == FIXTURE_MEMORY_BUSY,
	    "an incomplete utilization report preserves both outputs");
}

static void
check_memory(nvmlDevice_t device, nvmlDevice_t unavailable)
{
	memory_fn memory = CALL(memory_fn, "nvmlDeviceGetMemoryInfo");
	struct btop_memory mem = { 0 };

	if (memory == NULL)
		return;
	check(memory(device, &mem) == NVML_SUCCESS &&
	    mem.total == FIXTURE_MEMORY_TOTAL && mem.free == FIXTURE_MEMORY_FREE &&
	    mem.used == FIXTURE_MEMORY_USED,
	    "memory keeps all three 64-bit byte counts");
	CHECK_MONITOR(memory(unavailable, &mem), NVML_ERROR_NOT_SUPPORTED);
	check(mem.total == FIXTURE_MEMORY_TOTAL && mem.free == FIXTURE_MEMORY_FREE &&
	    mem.used == FIXTURE_MEMORY_USED, "incomplete memory preserves the output");
}

static void
check_pstate(nvmlDevice_t device, nvmlDevice_t unavailable)
{
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	int state = 0;

	if (pstate == NULL)
		return;
	check(pstate(device, &state) == NVML_SUCCESS && state == FIXTURE_PSTATE,
	    "power state comes from the provider");
	CHECK_MONITOR(pstate(unavailable, &state), NVML_ERROR_UNKNOWN);
	check(state == FIXTURE_PSTATE, "an RM failure preserves the power state output");
}

/* A video engine, on the device and on one the monitor cannot serve. */
static void
check_video(nvmlDevice_t device, nvmlDevice_t unavailable, const char *call,
    unsigned int busy, const char *what)
{
	video_fn fn = CALL(video_fn, call);
	unsigned int percent = 0, period = 1;

	if (fn == NULL)
		return;
	check(fn(device, &percent, &period) == NVML_SUCCESS &&
	    percent == busy && period == UNKNOWN_SAMPLE_PERIOD, what);
	CHECK_MONITOR(fn(unavailable, &percent, &period), NVML_ERROR_NO_DATA);
	check(percent == busy && period == UNKNOWN_SAMPLE_PERIOD,
	    "no sample preserves the outputs");
}

void
check_monitor_values(nvmlDevice_t device, nvmlDevice_t unavailable)
{
	check_utilization(device, unavailable);
	check_memory(device, unavailable);
	check_pstate(device, unavailable);
	check_video(device, unavailable, "nvmlDeviceGetEncoderUtilization",
	    FIXTURE_ENCODER_BUSY,
	    "encoder uses its engine value and marks the period unknown");
	check_video(device, unavailable, "nvmlDeviceGetDecoderUtilization",
	    FIXTURE_DECODER_BUSY,
	    "decoder uses its engine value and marks the period unknown");
}

/* A driver that reports the power, the temperature and the clocks: the values
 * come through in the units of NVML (mW, C, MHz), and a value too wide for the
 * call is an error, not a cut number. */
void
check_reported_values(nvmlDevice_t device, nvmlDevice_t too_wide)
{
	uint_fn draw = CALL(uint_fn, "nvmlDeviceGetPowerUsage");
	uint_fn limit = CALL(uint_fn, "nvmlDeviceGetPowerManagementLimit");
	selector_fn clock = CALL(selector_fn, "nvmlDeviceGetClockInfo");
	selector_fn temp = CALL(selector_fn, "nvmlDeviceGetTemperature");
	selector_fn threshold = CALL(selector_fn, "nvmlDeviceGetTemperatureThreshold");
	unsigned int value = 0, kept = 7;

	if (draw == NULL || limit == NULL || clock == NULL || temp == NULL ||
	    threshold == NULL)
		return;
	check(draw(device, &value) == NVML_SUCCESS && value == FIXTURE_POWER_DRAW_MW,
	    "power draw is the monitor value in mW");
	check(limit(device, &value) == NVML_SUCCESS && value == FIXTURE_POWER_LIMIT_MW,
	    "power limit is the monitor value in mW");
	check(temp(device, BTOP_TEMPERATURE_GPU, &value) == NVML_SUCCESS &&
	    value == FIXTURE_TEMPERATURE_C, "temperature is the monitor value in C");
	check(clock(device, BTOP_CLOCK_GRAPHICS, &value) == NVML_SUCCESS &&
	    value == FIXTURE_CLOCK_SM_MHZ, "the graphics clock is the SM clock");
	check(clock(device, BTOP_CLOCK_MEM, &value) == NVML_SUCCESS &&
	    value == FIXTURE_CLOCK_MEMORY_MHZ, "the memory clock is the monitor value");
	check(clock(device, BTOP_CLOCK_VIDEO, &value) == NVML_SUCCESS &&
	    value == FIXTURE_CLOCK_VIDEO_MHZ, "the video clock is the monitor value");
	CHECK_MONITOR(threshold(device, BTOP_TEMPERATURE_THRESHOLD_SHUTDOWN, &value),
	    NVML_ERROR_NOT_SUPPORTED);
	CHECK_MONITOR(draw(too_wide, &kept), NVML_ERROR_UNKNOWN);
	check(kept == 7, "a power value over 32 bits is an error and leaves the output");
}

/* The monitor itself fails: every monitor call says so, and a call that has no
 * source still says NOT_SUPPORTED (it never asked the driver). */
void
check_monitor_failure(nvmlDevice_t device)
{
	util_fn util = CALL(util_fn, "nvmlDeviceGetUtilizationRates");
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	uint_fn draw = CALL(uint_fn, "nvmlDeviceGetPowerUsage");
	selector_fn pcie = CALL(selector_fn, "nvmlDeviceGetPcieThroughput");
	struct btop_utilization rates = { 0 };
	unsigned int value = 5;
	int state = 5;

	if (util == NULL || pstate == NULL || draw == NULL || pcie == NULL)
		return;
	CHECK_MONITOR(util(device, &rates), NVML_ERROR_UNKNOWN);
	CHECK_MONITOR(pstate(device, &state), NVML_ERROR_UNKNOWN);
	CHECK_MONITOR(draw(device, &value), NVML_ERROR_UNKNOWN);
	CHECK_MONITOR(pcie(device, BTOP_PCIE_TX, &value), NVML_ERROR_NOT_SUPPORTED);
	check(rates.gpu == 0 && rates.memory == 0 && state == 5 && value == 5,
	    "a failed monitor leaves every output");
}

/* A monitor that has nothing to give: every monitor call says NOT_SUPPORTED,
 * and the calls that never ask the driver still say so. */
void
check_monitor_notsup(nvmlDevice_t device)
{
	util_fn util = CALL(util_fn, "nvmlDeviceGetUtilizationRates");
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	uint_fn draw = CALL(uint_fn, "nvmlDeviceGetPowerUsage");
	selector_fn pcie = CALL(selector_fn, "nvmlDeviceGetPcieThroughput");
	struct btop_utilization rates = { 0 };
	unsigned int value = 5;
	int state = 5;

	if (util == NULL || pstate == NULL || draw == NULL || pcie == NULL)
		return;
	CHECK_MONITOR(util(device, &rates), NVML_ERROR_NOT_SUPPORTED);
	CHECK_MONITOR(pstate(device, &state), NVML_ERROR_NOT_SUPPORTED);
	CHECK_MONITOR(draw(device, &value), NVML_ERROR_NOT_SUPPORTED);
	CHECK_MONITOR(pcie(device, BTOP_PCIE_TX, &value), NVML_ERROR_NOT_SUPPORTED);
	check(rates.gpu == 0 && rates.memory == 0 && state == 5 && value == 5,
	    "a monitor with nothing to give leaves every output");
}

/* A performance state past P15 is NVML_PSTATE_UNKNOWN, never a cut number. */
void
check_pstate_unknown(nvmlDevice_t device)
{
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	int state = 0;

	if (pstate == NULL)
		return;
	check(pstate(device, &state) == NVML_SUCCESS &&
	    state == NVML_PSTATE_UNKNOWN,
	    "a performance state past P15 is UNKNOWN");
}

/* A selector the enumeration does not have is INVALID_ARGUMENT, not a feature
 * the driver lacks. */
void
check_selectors(nvmlDevice_t device)
{
	selector_fn clock = CALL(selector_fn, "nvmlDeviceGetClockInfo");
	selector_fn temp = CALL(selector_fn, "nvmlDeviceGetTemperature");
	selector_fn threshold = CALL(selector_fn, "nvmlDeviceGetTemperatureThreshold");
	selector_fn pcie = CALL(selector_fn, "nvmlDeviceGetPcieThroughput");
	unsigned int value = 1;

	if (clock == NULL || temp == NULL || threshold == NULL || pcie == NULL)
		return;
	CHECK_MONITOR(clock(device, -1, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(clock(device, BTOP_UNKNOWN_SELECTOR, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(temp(device, -1, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(temp(device, BTOP_UNKNOWN_SELECTOR, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(threshold(device, BTOP_UNKNOWN_SELECTOR, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(pcie(device, BTOP_UNKNOWN_SELECTOR, &value), NVML_ERROR_INVALID_ARGUMENT);
	check(value == 1, "a bad selector leaves the output");
}

/* Before nvmlInit every monitoring call is UNINITIALIZED, whatever the handle. */
void
check_before_start(nvmlDevice_t handle)
{
	pstate_fn pstate = CALL(pstate_fn, "nvmlDeviceGetPowerState");
	selector_fn pcie = CALL(selector_fn, "nvmlDeviceGetPcieThroughput");
	int state = 0;
	unsigned int value = 0;

	if (pstate == NULL || pcie == NULL)
		return;
	CHECK_MONITOR(pstate(handle, &state), NVML_ERROR_UNINITIALIZED);
	CHECK_MONITOR(pcie(handle, BTOP_PCIE_TX, &value), NVML_ERROR_UNINITIALIZED);
}

/*
 * A handle the library did not give out, and one that cannot even be read,
 * is refused with the error code and not read: the answer is an error, not
 * a fault.  The address below is not mapped, so a library that reads the
 * handle before it checks it dies here.
 */
void
check_unreadable_handle(void)
{
	uint_fn draw = CALL(uint_fn, "nvmlDeviceGetPowerUsage");
	uint_fn limit = CALL(uint_fn, "nvmlDeviceGetPowerManagementLimit");
	selector_fn clock = CALL(selector_fn, "nvmlDeviceGetClockInfo");
	unsigned int value = 1;
	nvmlDevice_t unreadable = (nvmlDevice_t)(uintptr_t)1;

	if (draw == NULL || limit == NULL || clock == NULL)
		return;
	CHECK_MONITOR(draw(unreadable, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(limit(unreadable, &value), NVML_ERROR_INVALID_ARGUMENT);
	CHECK_MONITOR(clock(unreadable, BTOP_CLOCK_GRAPHICS, &value),
	    NVML_ERROR_INVALID_ARGUMENT);
	check(value == 1, "an unreadable handle leaves the output");
}
