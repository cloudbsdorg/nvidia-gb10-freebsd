/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of libnvidia-ml share: the calls of libnvrm, the state of the
 * library (how many times it was started, the devices) and the helpers the
 * device calls use.  The concerns are one file each: nvml_core.c (start, stop,
 * words of a code, versions), nvml_nvrm.c (the library of the native driver),
 * nvml_device.c (the devices), nvml_brand.c (the brand of a device name),
 * nvml_monitor.c (what a device is doing now) and nvml_alias.c (the
 * unversioned names of the calls that have a _v2).
 */
#ifndef CUDA_NATIVE_NVML_INTERNAL_H_
#define CUDA_NATIVE_NVML_INTERNAL_H_

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_monitor.h>

#include "nvml.h"

/* The library the shim talks to, and the variable that names another one (a
 * site that installs it under another name, and the tests).  A program that
 * runs with another's privilege does not take a library from its environment. */
#define NVML_NVRM_LIBRARY "libnvrm.so.1"
#define NVML_NVRM_LIBRARY_ENV "CUDA_NATIVE_NVRM_LIBRARY"

/* The version of this library: the string NVML reports and its parts. */
#define NVML_NATIVE_VERSION_MAJOR 12
#define NVML_NATIVE_VERSION_MINOR 0
#define NVML_NATIVE_VERSION_PATCH 0
#define NVML_NATIVE_VERSION_STRING "12.0.0"

/* The calls of libnvrm the shim makes. */
struct nvml_nvrm_api {
	int (*enumerate)(nvrm_ctx **, const nvrm_enum_opts *, char *, size_t);
	void (*close)(nvrm_ctx *);
	unsigned (*device_count)(const nvrm_ctx *);
	nvrm_device *(*device_get)(const nvrm_ctx *, unsigned);
	const nvrm_device_info *(*device_info_get)(const nvrm_device *);
	const nvrm_version *(*driver_version)(const nvrm_ctx *);
	/* Optional: a libnvrm that predates the monitor leaves it NULL, and
	 * the monitor calls answer NVML_ERROR_NOT_SUPPORTED. */
	int (*monitor_query)(const nvrm_device *, nvrm_monitor_stats *);
};

/* One device of the library: what the handle points to. */
struct nvmlDevice_st {
	unsigned index;
	nvrm_device *device;
};

/* The state of the library, under the lock. */
struct nvml_state {
	pthread_mutex_t lock;
	unsigned started;		/* nvmlInit calls not yet shut down */
	nvrm_ctx *ctx;
	unsigned count;
	struct nvmlDevice_st devices[NVRM_MAX_GPUS];
};
extern struct nvml_state nvml_state;

/* nvml_nvrm.c: load libnvrm once; 0, or the code to return. */
nvmlReturn_t nvml_nvrm_load(const struct nvml_nvrm_api **api);

/* nvml_core.c: copy a string into the caller's buffer of LENGTH bytes. */
nvmlReturn_t nvml_copy_string(const char *text, char *buffer,
    unsigned int length);

/* nvml_brand.c: the brand of the marketing name of a device; UNKNOWN for a
 * name the table does not know. */
nvmlBrandType_t nvml_brand_of_name(const char *name);

/* nvml_device.c: read a bus id "domain:bus:device.function" (hexadecimal).
 * 0, or -1 for text that is not one. */
struct nvml_pci_id {
	uint64_t domain, bus, device, function;
};
int nvml_parse_pci_bus_id(const char *text, struct nvml_pci_id *id);

#endif /* CUDA_NATIVE_NVML_INTERNAL_H_ */
