/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvml_test.c - test of libnvidia-ml.  The library is opened
 * the way ggml-cuda opens it (dlopen of libnvidia-ml.so.1 and dlsym of each
 * call), so the test also proves what is exported.  Modes, by argument:
 *   devices   two fake devices: every call, the refusals and the counting
 *   nodriver  libnvrm answers that there is no driver
 *   empty     libnvrm finds no GPU
 *   nolib     libnvrm is not installed
 *   aliases   legacy entry points share the v2 behavior and lifetime
 *   btop      the 17 names btop loads and the monitoring calls
 *   reported  a monitor that reports power, temperature and clocks
 *   monitorfail  a monitor that fails
 *   monitordenied, monitorlost, monitormalformed  the NVML code of each
 *   exports   nothing but the calls of nvml.h is exported
 * Every check prints ok or FAIL; the exit status is the number of failures.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

#include "nvml_test.h"
#include "monitor_fixture.h"

static int failures;

void
check(int condition, const char *what)
{
	if (condition) {
		printf("ok   %s\n", what);
	} else {
		printf("FAIL %s\n", what);
		failures++;
	}
}

static void *lib;

void *
symbol(const char *name)
{
	void *p = dlsym(lib, name);

	if (p == NULL) {
		printf("FAIL the library exports %s\n", name);
		failures++;
	}
	return (p);
}

typedef nvmlReturn_t (*init_fn)(void);
typedef nvmlReturn_t (*shutdown_fn)(void);
typedef nvmlReturn_t (*count_fn)(unsigned int *);
typedef nvmlReturn_t (*index_fn)(unsigned int, nvmlDevice_t *);
typedef nvmlReturn_t (*pci_fn)(const char *, nvmlDevice_t *);
typedef nvmlReturn_t (*brand_fn)(nvmlDevice_t, nvmlBrandType_t *);
typedef nvmlReturn_t (*name_fn)(nvmlDevice_t, char *, unsigned int);
typedef nvmlReturn_t (*version_fn)(char *, unsigned int);
typedef const char *(*error_fn)(nvmlReturn_t);
typedef nvmlReturn_t (*flags_fn)(unsigned int);

/* A flag nvmlInitWithFlags does not know. */
#define UNKNOWN_FLAG 0x80u

/* The calls the device mode uses, looked up like ggml-cuda does. */
struct api {
	init_fn init;
	shutdown_fn stop;
	count_fn count;
	index_fn by_index;
	pci_fn by_pci;
	brand_fn brand;
	name_fn name;
	version_fn driver, nvml;
	error_fn words;
	flags_fn init_flags;
};

static int
load_api(struct api *a)
{
	a->init = CALL(init_fn, "nvmlInit_v2");
	a->stop = CALL(shutdown_fn, "nvmlShutdown");
	a->count = CALL(count_fn, "nvmlDeviceGetCount_v2");
	a->by_index = CALL(index_fn, "nvmlDeviceGetHandleByIndex_v2");
	a->by_pci = CALL(pci_fn, "nvmlDeviceGetHandleByPciBusId_v2");
	a->brand = CALL(brand_fn, "nvmlDeviceGetBrand");
	a->name = CALL(name_fn, "nvmlDeviceGetName");
	a->driver = CALL(version_fn, "nvmlSystemGetDriverVersion");
	a->nvml = CALL(version_fn, "nvmlSystemGetNVMLVersion");
	a->words = CALL(error_fn, "nvmlErrorString");
	a->init_flags = CALL(flags_fn, "nvmlInitWithFlags");
	return a->init && a->stop && a->count && a->by_index && a->by_pci &&
	    a->brand && a->name && a->driver && a->nvml && a->words && a->init_flags;
}

static void
check_before_init(const struct api *a)
{
	unsigned int n = 99;
	nvmlDevice_t d = NULL;

	check(a->count(&n) == NVML_ERROR_UNINITIALIZED, "a call before nvmlInit_v2 is UNINITIALIZED");
	check(a->by_index(0, &d) == NVML_ERROR_UNINITIALIZED, "a handle before nvmlInit_v2 is UNINITIALIZED");
	check(a->stop() == NVML_ERROR_UNINITIALIZED, "nvmlShutdown before nvmlInit_v2 is UNINITIALIZED");
}

static void
check_handles(const struct api *a, nvmlDevice_t *d0, nvmlDevice_t *d1)
{
	nvmlDevice_t other = NULL;
	unsigned int n = 99;

	check(a->count(&n) == NVML_SUCCESS && n == 2, "two devices are counted");
	check(a->count(NULL) == NVML_ERROR_INVALID_ARGUMENT, "a null count pointer is INVALID_ARGUMENT");
	check(a->by_index(0, d0) == NVML_SUCCESS && a->by_index(1, d1) == NVML_SUCCESS &&
	    *d0 != NULL && *d1 != NULL && *d0 != *d1, "a handle for each index, and they differ");
	check(a->by_index(2, &other) == NVML_ERROR_INVALID_ARGUMENT, "an index past the count is INVALID_ARGUMENT");
	check(a->by_index(0, NULL) == NVML_ERROR_INVALID_ARGUMENT, "a null handle pointer is INVALID_ARGUMENT");
}

static void
check_pci(const struct api *a, nvmlDevice_t d0, nvmlDevice_t d1)
{
	nvmlDevice_t other = NULL;

	check(a->by_pci("0000:01:00.0", &other) == NVML_SUCCESS && other == d0, "the bus id 0000:01:00.0 is device 0 (the way ggml writes it)");
	check(a->by_pci("0000:41:00.0", &other) == NVML_SUCCESS && other == d1, "the bus id 0000:41:00.0 is device 1");
	check(a->by_pci("0:1:0.0", &other) == NVML_SUCCESS && other == d0, "a bus id with short fields is read");
	check(a->by_pci("00000000:0A:00.0", &other) == NVML_ERROR_NOT_FOUND, "a bus id no device has is NOT_FOUND");
	check(a->by_pci("0000:01:00.0x", &other) == NVML_ERROR_INVALID_ARGUMENT, "a bus id with trailing text is INVALID_ARGUMENT");
	check(a->by_pci("0000:01:00", &other) == NVML_ERROR_INVALID_ARGUMENT, "a bus id with no function is INVALID_ARGUMENT");
	check(a->by_pci("", &other) == NVML_ERROR_INVALID_ARGUMENT, "an empty bus id is INVALID_ARGUMENT");
	check(a->by_pci("123456789:01:00.0", &other) == NVML_ERROR_INVALID_ARGUMENT, "a domain of nine digits is INVALID_ARGUMENT");
	check(a->by_pci(NULL, &other) == NVML_ERROR_INVALID_ARGUMENT, "a null bus id is INVALID_ARGUMENT");
}

static void
check_brand_name(const struct api *a, nvmlDevice_t d0, nvmlDevice_t d1)
{
	nvmlBrandType_t type = NVML_BRAND_UNKNOWN;
	char text[NVML_DEVICE_NAME_BUFFER_SIZE], small[4];

	check(a->brand(d0, &type) == NVML_SUCCESS && type == NVML_BRAND_GEFORCE, "GeForce RTX 5060 Ti is the GEFORCE brand");
	check(a->brand(d1, &type) == NVML_SUCCESS && type == NVML_BRAND_NVIDIA_RTX, "RTX PRO 6000 Blackwell is the NVIDIA_RTX brand");
	check(a->brand(NULL, &type) == NVML_ERROR_INVALID_ARGUMENT && a->brand(d0, NULL) == NVML_ERROR_INVALID_ARGUMENT, "a null device or type is INVALID_ARGUMENT");
	check(a->name(d0, text, sizeof(text)) == NVML_SUCCESS && strcmp(text, "NVIDIA GeForce RTX 5060 Ti") == 0, "the name is the driver's marketing name");
	check(a->name(d0, small, sizeof(small)) == NVML_ERROR_INSUFFICIENT_SIZE, "a buffer too small is INSUFFICIENT_SIZE");
	check(a->name(d0, NULL, 8) == NVML_ERROR_INVALID_ARGUMENT, "a null name buffer is INVALID_ARGUMENT");
}

static void
check_versions_and_words(const struct api *a)
{
	char text[NVML_DEVICE_NAME_BUFFER_SIZE], small[4];

	check(a->driver(text, sizeof(text)) == NVML_SUCCESS && strcmp(text, "580.119.02") == 0, "the driver version is the one libnvrm reports");
	check(a->driver(small, sizeof(small)) == NVML_ERROR_INSUFFICIENT_SIZE, "the driver version in a small buffer is INSUFFICIENT_SIZE");
	check(a->nvml(text, sizeof(text)) == NVML_SUCCESS && strcmp(text, "12.0.0") == 0, "the NVML version string");
	check(strcmp(a->words(NVML_SUCCESS), "Success") == 0 && strcmp(a->words(NVML_ERROR_DRIVER_NOT_LOADED), "Driver Not Loaded") == 0 &&
	    strcmp(a->words((nvmlReturn_t)12345), "Unknown Error") == 0, "nvmlErrorString gives the words of a code");
}

static void
check_counting(const struct api *a)
{
	unsigned int n = 99;

	check(a->init_flags(NVML_INIT_FLAG_NO_GPUS) == NVML_SUCCESS && a->stop() == NVML_SUCCESS,
	    "nvmlInitWithFlags(NO_GPUS) starts and stops beside a running library");
	check(a->init() == NVML_SUCCESS, "a second nvmlInit_v2 counts");
	check(a->stop() == NVML_SUCCESS && a->count(&n) == NVML_SUCCESS && n == 2, "the first shutdown keeps the devices");
	check(a->stop() == NVML_SUCCESS && a->count(&n) == NVML_ERROR_UNINITIALIZED, "the last shutdown releases them");
	check(a->init() == NVML_SUCCESS && a->count(&n) == NVML_SUCCESS && n == 2 && a->stop() == NVML_SUCCESS, "the library starts again");
}

static void
mode_devices(void)
{
	struct api a;
	nvmlDevice_t d0 = NULL, d1 = NULL;

	if (!load_api(&a))
		return;
	check_before_init(&a);
	check(a.init() == NVML_SUCCESS, "nvmlInit_v2 succeeds over the fake libnvrm");
	check_handles(&a, &d0, &d1);
	check_pci(&a, d0, d1);
	check_brand_name(&a, d0, d1);
	check_versions_and_words(&a);
	check_counting(&a);
}

static void
mode_init_fails(nvmlReturn_t want, const char *what, int expect_count)
{
	init_fn init = CALL(init_fn, "nvmlInit_v2");
	shutdown_fn stop = CALL(shutdown_fn, "nvmlShutdown");
	count_fn count = CALL(count_fn, "nvmlDeviceGetCount_v2");
	unsigned int n = 99;
	nvmlReturn_t result;

	if (!init || !stop || !count)
		return;
	result = init();
	check(result == want, what);
	if (expect_count) {
		check(count(&n) == NVML_SUCCESS && n == 0, "no GPU is a count of 0");
		check(stop() == NVML_SUCCESS, "nvmlShutdown after an empty start succeeds");
	} else {
		check(count(&n) == NVML_ERROR_UNINITIALIZED, "a failed start leaves the library uninitialised");
	}
}

static void
mode_nogpus(void)
{
	flags_fn flags = CALL(flags_fn, "nvmlInitWithFlags");
	count_fn count = CALL(count_fn, "nvmlDeviceGetCount_v2");
	shutdown_fn stop = CALL(shutdown_fn, "nvmlShutdown");
	unsigned int n = 99;

	if (!flags || !count || !stop)
		return;
	check(flags(NVML_INIT_FLAG_NO_GPUS) == NVML_SUCCESS, "NO_GPUS starts with no libnvrm at all");
	check(count(&n) == NVML_SUCCESS && n == 0, "NO_GPUS gives a count of 0");
	check(stop() == NVML_SUCCESS && count(&n) == NVML_ERROR_UNINITIALIZED, "NO_GPUS stops cleanly");
}

static void
mode_aliases(void)
{
	init_fn init = CALL(init_fn, "nvmlInit");
	init_fn init_v2 = CALL(init_fn, "nvmlInit_v2");
	count_fn count = CALL(count_fn, "nvmlDeviceGetCount");
	index_fn index = CALL(index_fn, "nvmlDeviceGetHandleByIndex");
	index_fn index_v2 = CALL(index_fn, "nvmlDeviceGetHandleByIndex_v2");
	shutdown_fn stop = CALL(shutdown_fn, "nvmlShutdown");
	nvmlDevice_t device = NULL, versioned = NULL;
	unsigned int n = 0;

	if (!init || !init_v2 || !count || !index || !index_v2 || !stop)
		return;
	check(count(&n) == NVML_ERROR_UNINITIALIZED &&
	    index(0, &device) == NVML_ERROR_UNINITIALIZED,
	    "unversioned lookups require initialization");
	check(init() == NVML_SUCCESS, "nvmlInit starts NVML");
	check(count(&n) == NVML_SUCCESS && n == 2,
	    "unversioned count sees both devices");
	check(index(0, &device) == NVML_SUCCESS &&
	    index_v2(0, &versioned) == NVML_SUCCESS &&
	    device != NULL && device == versioned,
	    "both index names return the same handle");
	check(count(NULL) == NVML_ERROR_INVALID_ARGUMENT,
	    "unversioned count refuses a null output");
	check(index(n, &device) == NVML_ERROR_INVALID_ARGUMENT &&
	    index(0, NULL) == NVML_ERROR_INVALID_ARGUMENT,
	    "unversioned index refuses a bad index or null output");
	check(init_v2() == NVML_SUCCESS && stop() == NVML_SUCCESS &&
	    count(&n) == NVML_SUCCESS && stop() == NVML_SUCCESS &&
	    count(&n) == NVML_ERROR_UNINITIALIZED,
	    "both initialization names share the same shutdown count");
}

/* Keep the required dlsym set in btop's lookup order. */
static void
check_btop_exports(void)
{
	static const char *const names[] = {
		"nvmlErrorString",
		"nvmlInit",
		"nvmlShutdown",
		"nvmlDeviceGetCount",
		"nvmlDeviceGetHandleByIndex",
		"nvmlDeviceGetName",
		"nvmlDeviceGetPowerManagementLimit",
		"nvmlDeviceGetTemperatureThreshold",
		"nvmlDeviceGetUtilizationRates",
		"nvmlDeviceGetClockInfo",
		"nvmlDeviceGetPowerUsage",
		"nvmlDeviceGetPowerState",
		"nvmlDeviceGetTemperature",
		"nvmlDeviceGetMemoryInfo",
		"nvmlDeviceGetPcieThroughput",
		"nvmlDeviceGetEncoderUtilization",
		"nvmlDeviceGetDecoderUtilization",
	};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		check(dlsym(lib, names[i]) != NULL, names[i]);
}

static void
mode_btop(void)
{
	struct api a;
	nvmlDevice_t device = NULL, unavailable = NULL;

	check_btop_exports();
	if (!load_api(&a))
		return;
	check_before_start((nvmlDevice_t)&a);
	if (a.init() != NVML_SUCCESS || a.by_index(0, &device) != NVML_SUCCESS ||
	    a.by_index(1, &unavailable) != NVML_SUCCESS) {
		check(false, "the monitor test opens a fake device");
		return;
	}
	/* A real object with a different address from any NVML handle. */
	check_unsupported(device, (nvmlDevice_t)&a);
	check_monitor_arguments(device, (nvmlDevice_t)&a);
	check_monitor_values(device, unavailable);
	check_selectors(device);
	check(a.stop() == NVML_SUCCESS, "stop after the monitor checks");
}

/* The monitor fills the power, the temperature and the clocks, or fails. */
static void
mode_monitor_reported(int fails)
{
	struct api a;
	nvmlDevice_t device = NULL, other = NULL;

	if (!load_api(&a))
		return;
	if (a.init() != NVML_SUCCESS || a.by_index(0, &device) != NVML_SUCCESS ||
	    a.by_index(1, &other) != NVML_SUCCESS) {
		check(false, "the monitor test opens a fake device");
		return;
	}
	if (fails)
		check_monitor_failure(device);
	else
		check_reported_values(device, other);
	check(a.stop() == NVML_SUCCESS, "stop after the monitor checks");
}

/* A handle that is not ours and cannot be read: an error, not a fault. */
static void
mode_badhandle(void)
{
	struct api a;

	if (!load_api(&a))
		return;
	if (a.init() != NVML_SUCCESS) {
		check(false, "the handle test starts the library");
		return;
	}
	check_unreadable_handle();
	check(a.stop() == NVML_SUCCESS, "stop after the handle check");
}

/* A monitor that has nothing to give, and a performance state past P15. */
static void
mode_monitor_edge(int big_pstate)
{
	struct api a;
	nvmlDevice_t device = NULL;

	if (!load_api(&a))
		return;
	if (a.init() != NVML_SUCCESS || a.by_index(0, &device) != NVML_SUCCESS) {
		check(false, "the monitor test opens a fake device");
		return;
	}
	if (big_pstate)
		check_pstate_unknown(device);
	else
		check_monitor_notsup(device);
	check(a.stop() == NVML_SUCCESS, "stop after the monitor checks");
}

/* The monitor of libnvrm answers a refusal, a loss or a broken sample: each
 * has its own NVML code, for the memory and the utilization alike (the
 * sample past 100 percent spoils the utilization only). */
static void
mode_monitor_codes(nvmlReturn_t memory_code, nvmlReturn_t utilization_code)
{
	typedef __typeof__(&nvmlDeviceGetMemoryInfo) memory_fn;
	typedef __typeof__(&nvmlDeviceGetUtilizationRates) utilization_fn;
	memory_fn memory = CALL(memory_fn, "nvmlDeviceGetMemoryInfo");
	utilization_fn utilization =
	    CALL(utilization_fn, "nvmlDeviceGetUtilizationRates");
	nvmlMemory_t bytes = { 0 };
	nvmlUtilization_t rates = { 0 };
	struct api a;
	nvmlDevice_t device = NULL;

	if (memory == NULL || utilization == NULL || !load_api(&a))
		return;
	if (a.init() != NVML_SUCCESS || a.by_index(0, &device) != NVML_SUCCESS) {
		check(false, "the monitor test opens a fake device");
		return;
	}
	typedef __typeof__(&nvmlDeviceGetEncoderUtilization) video_fn;
	video_fn video[] = { CALL(video_fn, "nvmlDeviceGetEncoderUtilization"),
	    CALL(video_fn, "nvmlDeviceGetDecoderUtilization") };

	for (unsigned i = 0; i < sizeof(video) / sizeof(video[0]); i++) {
		unsigned busy = 1, period = 1;
		check(video[i] != NULL && video[i](device, &busy, &period) ==
		    utilization_code && busy == 1 && period == 1,
		    "invalid video samples leave both outputs intact");
	}
	check(memory(device, &bytes) == memory_code, "memory status");
	check(utilization(device, &rates) == utilization_code, "utilization status");
	if (utilization_code != NVML_SUCCESS)
		check(rates.gpu == 0 && rates.memory == 0,
		    "utilization output remains intact on error");
	check(a.stop() == NVML_SUCCESS, "stop after the monitor checks");
}

static void
mode_exports(void)
{
	static const char *const names[] = {
		"nvmlInit_v2", "nvmlInitWithFlags", "nvmlShutdown",
		"nvmlErrorString", "nvmlSystemGetDriverVersion",
		"nvmlSystemGetNVMLVersion", "nvmlDeviceGetCount_v2",
		"nvmlDeviceGetHandleByIndex_v2",
		"nvmlDeviceGetHandleByPciBusId_v2", "nvmlDeviceGetName",
		"nvmlDeviceGetBrand",
	};
	static const char *const absent[] = {
		"nvml_state", "nvml_brand_of_name", "nvml_nvrm_load",
	};
	flags_fn flags;
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		check(dlsym(lib, names[i]) != NULL, names[i]);
	for (i = 0; i < sizeof(absent) / sizeof(absent[0]); i++)
		check(dlsym(lib, absent[i]) == NULL, absent[i]);
	flags = CALL(flags_fn, "nvmlInitWithFlags");
	if (flags != NULL)
		check(flags(UNKNOWN_FLAG) == NVML_ERROR_INVALID_ARGUMENT, "nvmlInitWithFlags refuses a flag it does not know");
}

int
main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "devices";

	lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
	if (lib == NULL) {
		printf("FAIL dlopen libnvidia-ml.so.1: %s\n", dlerror());
		return (99);
	}
	if (strcmp(mode, "devices") == 0)
		mode_devices();
	else if (strcmp(mode, "nodriver") == 0)
		mode_init_fails(NVML_ERROR_DRIVER_NOT_LOADED, "nvmlInit_v2 with no driver is DRIVER_NOT_LOADED", 0);
	else if (strcmp(mode, "nolib") == 0)
		mode_init_fails(NVML_ERROR_DRIVER_NOT_LOADED, "nvmlInit_v2 with no libnvrm is DRIVER_NOT_LOADED", 0);
	else if (strcmp(mode, "empty") == 0)
		mode_init_fails(NVML_SUCCESS, "nvmlInit_v2 with no GPU succeeds", 1);
	else if (strcmp(mode, "nogpus") == 0)
		mode_nogpus();
	else if (strcmp(mode, "aliases") == 0)
		mode_aliases();
	else if (strcmp(mode, "btop") == 0)
		mode_btop();
	else if (strcmp(mode, "reported") == 0)
		mode_monitor_reported(0);
	else if (strcmp(mode, "monitorfail") == 0)
		mode_monitor_reported(1);
	else if (strcmp(mode, "badhandle") == 0)
		mode_badhandle();
	else if (strcmp(mode, "monitornotsup") == 0)
		mode_monitor_edge(0);
	else if (strcmp(mode, "pstatebig") == 0)
		mode_monitor_edge(1);
	else if (strcmp(mode, "monitordenied") == 0)
		mode_monitor_codes(NVML_ERROR_NO_PERMISSION, NVML_ERROR_NO_PERMISSION);
	else if (strcmp(mode, "monitorlost") == 0)
		mode_monitor_codes(NVML_ERROR_GPU_IS_LOST, NVML_ERROR_GPU_IS_LOST);
	else if (strcmp(mode, "monitormalformed") == 0)
		mode_monitor_codes(NVML_SUCCESS, NVML_ERROR_UNKNOWN);
	else if (strcmp(mode, "exports") == 0)
		mode_exports();
	else
		return (98);
	return (failures);
}
