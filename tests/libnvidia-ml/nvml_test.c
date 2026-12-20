/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvml_test.c - test of libnvidia-ml (Track #2433).  The library is opened
 * the way ggml-cuda opens it (dlopen of libnvidia-ml.so.1 and dlsym of each
 * call), so the test also proves what is exported.  Modes, by argument:
 *   devices   two fake devices: every call, the refusals and the counting
 *   nodriver  libnvrm answers that there is no driver
 *   empty     libnvrm finds no GPU
 *   nolib     libnvrm is not installed
 *   exports   nothing but the calls of nvml.h is exported
 * Every check prints ok or FAIL; the exit status is the number of failures.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvml.h"
#include "monitor_fixture.h"

static int failures;

static void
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

static void *
symbol(const char *name)
{
	void *p = dlsym(lib, name);

	if (p == NULL) {
		printf("FAIL the library exports %s\n", name);
		failures++;
	}
	return (p);
}

#define CALL(type, name) ((type)symbol(name))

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

typedef __typeof__(&nvmlDeviceGetMemoryInfo) memory_fn;
typedef __typeof__(&nvmlDeviceGetUtilizationRates) utilization_fn;

static void
check_monitor_values(nvmlDevice_t device, memory_fn memory,
    utilization_fn utilization)
{
	static const struct {
		const char *mode;
		nvmlReturn_t memory;
		nvmlReturn_t utilization;
	} cases[] = {
		{ .mode = "missing", .memory = NVML_ERROR_NOT_SUPPORTED,
		    .utilization = NVML_ERROR_NOT_SUPPORTED },
		{ .mode = "unsupported", .memory = NVML_ERROR_NOT_SUPPORTED,
		    .utilization = NVML_ERROR_NOT_SUPPORTED },
		{ .mode = "denied", .memory = NVML_ERROR_NO_PERMISSION,
		    .utilization = NVML_ERROR_NO_PERMISSION },
		{ .mode = "lost", .memory = NVML_ERROR_GPU_IS_LOST,
		    .utilization = NVML_ERROR_GPU_IS_LOST },
		{ .mode = "failed", .memory = NVML_ERROR_UNKNOWN,
		    .utilization = NVML_ERROR_UNKNOWN },
		{ .mode = "malformed", .memory = NVML_SUCCESS,
		    .utilization = NVML_ERROR_UNKNOWN },
	};
	const char *mode = getenv("FAKE_NVRM_MONITOR");
	nvmlReturn_t memory_result = NVML_SUCCESS, utilization_result = NVML_SUCCESS;
	nvmlMemory_t bytes = { 0 };
	nvmlUtilization_t rates = { 0 };

	for (size_t i = 0; mode != NULL && i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (strcmp(mode, cases[i].mode) == 0) {
			memory_result = cases[i].memory;
			utilization_result = cases[i].utilization;
			break;
		}
	}
	check(memory(device, &bytes) == memory_result, "memory status");
	check(utilization(device, &rates) == utilization_result, "utilization status");
	if (memory_result == NVML_SUCCESS)
		check(bytes.total == FIXTURE_TOTAL_BYTES && bytes.free == FIXTURE_FREE_BYTES &&
		    bytes.used == FIXTURE_TOTAL_BYTES - FIXTURE_FREE_BYTES, "framebuffer bytes");
	else
		check(bytes.total == 0 && bytes.free == 0 && bytes.used == 0,
		    "memory output remains intact on error");
	if (utilization_result == NVML_SUCCESS)
		check(rates.gpu == FIXTURE_GPU_PERCENT && rates.memory == FIXTURE_MEMORY_PERCENT,
		    "graphics and memory utilization percentages");
	else
		check(rates.gpu == 0 && rates.memory == 0,
		    "utilization output remains intact on error");
}

static void
mode_monitor(void)
{
	memory_fn memory = CALL(memory_fn, "nvmlDeviceGetMemoryInfo");
	utilization_fn utilization = CALL(utilization_fn, "nvmlDeviceGetUtilizationRates");
	nvmlMemory_t bytes = { 0 };
	nvmlUtilization_t rates = { 0 };
	struct api a;
	nvmlDevice_t device = NULL, foreign = (nvmlDevice_t)&bytes;

	if (memory == NULL || utilization == NULL || !load_api(&a))
		return;
	check(memory(foreign, &bytes) == NVML_ERROR_UNINITIALIZED &&
	    utilization(foreign, &rates) == NVML_ERROR_UNINITIALIZED,
	    "monitor requires initialization");
	check(a.init() == NVML_SUCCESS &&
	    a.by_index(0, &device) == NVML_SUCCESS, "open the monitored device");
	check(memory(NULL, &bytes) == NVML_ERROR_INVALID_ARGUMENT &&
	    memory(device, NULL) == NVML_ERROR_INVALID_ARGUMENT &&
	    memory(foreign, &bytes) == NVML_ERROR_INVALID_ARGUMENT,
	    "memory rejects null arguments and foreign handles");
	check(utilization(NULL, &rates) == NVML_ERROR_INVALID_ARGUMENT &&
	    utilization(device, NULL) == NVML_ERROR_INVALID_ARGUMENT &&
	    utilization(foreign, &rates) == NVML_ERROR_INVALID_ARGUMENT,
	    "utilization rejects null arguments and foreign handles");
	check_monitor_values(device, memory, utilization);
	check(a.stop() == NVML_SUCCESS, "close the monitored device");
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
		"nvmlDeviceGetBrand", "nvmlDeviceGetMemoryInfo",
		"nvmlDeviceGetUtilizationRates",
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
	else if (strcmp(mode, "exports") == 0)
		mode_exports();
	else if (strcmp(mode, "monitor") == 0)
		mode_monitor();
	else
		return (98);
	return (failures);
}
