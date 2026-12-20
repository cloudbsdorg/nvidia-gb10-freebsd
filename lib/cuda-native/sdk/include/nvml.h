/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <nvml.h> - cuda-native SDK (Track #2433).  The subset of the NVIDIA
 * Management Library API that ggml-cuda and the programs that monitor a GPU
 * call first, written from the public NVML API reference: the return codes,
 * the brand, and the calls that start and stop the library, name a device and
 * find it by its index or its PCI bus id.  The library behind it is our
 * libnvidia-ml.so.1 (lib/libnvidia-ml), which answers through libnvrm and
 * refuses with NVML_ERROR_DRIVER_NOT_LOADED when there is no native driver.
 * A call this header does not declare is not in the library either; a
 * program that looks it up with dlsym gets a null pointer, as it does on a
 * driver that predates the call.
 *
 * Like the real library, the functions are looked up by name at run time by
 * programs that do not want to link it (ggml-cuda does), and each call is
 * safe from several threads.
 */
#ifndef __nvml_nvml_h__
#define __nvml_nvml_h__

#ifdef __cplusplus
extern "C" {
#endif

/* The version of the API this header describes. */
#define NVML_API_VERSION 12
#define NVML_API_VERSION_STR "12"

/* The sizes of the buffers the string calls fill. */
#define NVML_DEVICE_NAME_BUFFER_SIZE 64
#define NVML_DEVICE_NAME_V2_BUFFER_SIZE 96
#define NVML_DEVICE_PCI_BUS_ID_BUFFER_SIZE 32
#define NVML_DEVICE_PCI_BUS_ID_BUFFER_V2_SIZE 16
#define NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE 80
#define NVML_SYSTEM_NVML_VERSION_BUFFER_SIZE 80

/* nvmlInitWithFlags: the flags this library knows. */
#define NVML_INIT_FLAG_NO_GPUS 1
#define NVML_INIT_FLAG_NO_ATTACH 2

typedef struct nvmlDevice_st *nvmlDevice_t;

typedef enum nvmlReturn_enum {
	/* the codes 0 to 29 are consecutive, in the order of the NVML reference */
	NVML_SUCCESS = 0,
	NVML_ERROR_UNINITIALIZED,
	NVML_ERROR_INVALID_ARGUMENT,
	NVML_ERROR_NOT_SUPPORTED,
	NVML_ERROR_NO_PERMISSION,
	NVML_ERROR_ALREADY_INITIALIZED,
	NVML_ERROR_NOT_FOUND,
	NVML_ERROR_INSUFFICIENT_SIZE,
	NVML_ERROR_INSUFFICIENT_POWER,
	NVML_ERROR_DRIVER_NOT_LOADED,
	NVML_ERROR_TIMEOUT,
	NVML_ERROR_IRQ_ISSUE,
	NVML_ERROR_LIBRARY_NOT_FOUND,
	NVML_ERROR_FUNCTION_NOT_FOUND,
	NVML_ERROR_CORRUPTED_INFOROM,
	NVML_ERROR_GPU_IS_LOST,
	NVML_ERROR_RESET_REQUIRED,
	NVML_ERROR_OPERATING_SYSTEM,
	NVML_ERROR_LIB_RM_VERSION_MISMATCH,
	NVML_ERROR_IN_USE,
	NVML_ERROR_MEMORY,
	NVML_ERROR_NO_DATA,
	NVML_ERROR_VGPU_ECC_NOT_SUPPORTED,
	NVML_ERROR_INSUFFICIENT_RESOURCES,
	NVML_ERROR_FREQ_NOT_SUPPORTED,
	NVML_ERROR_ARGUMENT_VERSION_MISMATCH,
	NVML_ERROR_DEPRECATED,
	NVML_ERROR_NOT_READY,
	NVML_ERROR_GPU_NOT_FOUND,
	NVML_ERROR_INVALID_STATE,
	NVML_ERROR_UNKNOWN = 999
} nvmlReturn_t;

typedef enum nvmlBrandType_enum {
	NVML_BRAND_UNKNOWN = 0,
	NVML_BRAND_QUADRO = 1,
	NVML_BRAND_TESLA = 2,
	NVML_BRAND_NVS = 3,
	NVML_BRAND_GRID = 4,
	NVML_BRAND_GEFORCE = 5,
	NVML_BRAND_TITAN = 6,
	NVML_BRAND_NVIDIA_VAPPS = 7,
	NVML_BRAND_NVIDIA_VPC = 8,
	NVML_BRAND_NVIDIA_VCS = 9,
	NVML_BRAND_NVIDIA_VWS = 10,
	NVML_BRAND_NVIDIA_CLOUD_GAMING = 11,
	NVML_BRAND_NVIDIA_VGAMING = NVML_BRAND_NVIDIA_CLOUD_GAMING,
	NVML_BRAND_QUADRO_RTX = 12,
	NVML_BRAND_NVIDIA_RTX = 13,
	NVML_BRAND_NVIDIA = 14,
	NVML_BRAND_GEFORCE_RTX = 15,
	NVML_BRAND_TITAN_RTX = 16,
	NVML_BRAND_COUNT
} nvmlBrandType_t;

/* Framebuffer memory in bytes. */
typedef struct nvmlMemory_st {
	unsigned long long total;
	unsigned long long free;
	unsigned long long used;
} nvmlMemory_t;

/* Percentage of the sampling interval spent on GPU or memory work. */
typedef struct nvmlUtilization_st {
	unsigned int gpu;
	unsigned int memory;
} nvmlUtilization_t;

/* The unversioned names of the calls that have a versioned one. */
#ifndef NVML_NO_UNVERSIONED_FUNC_DEFS
#define nvmlInit nvmlInit_v2
#define nvmlDeviceGetCount nvmlDeviceGetCount_v2
#define nvmlDeviceGetHandleByIndex nvmlDeviceGetHandleByIndex_v2
#define nvmlDeviceGetHandleByPciBusId nvmlDeviceGetHandleByPciBusId_v2
#endif

/* Start and stop the library; each start is paired with a stop. */
nvmlReturn_t nvmlInit_v2(void);
nvmlReturn_t nvmlInitWithFlags(unsigned int flags);
nvmlReturn_t nvmlShutdown(void);
/* The words of a return code; always a string. */
const char *nvmlErrorString(nvmlReturn_t result);

nvmlReturn_t nvmlSystemGetDriverVersion(char *version, unsigned int length);
nvmlReturn_t nvmlSystemGetNVMLVersion(char *version, unsigned int length);

nvmlReturn_t nvmlDeviceGetCount_v2(unsigned int *deviceCount);
nvmlReturn_t nvmlDeviceGetHandleByIndex_v2(unsigned int index,
    nvmlDevice_t *device);
/* The bus id is "domain:bus:device.function" in hexadecimal. */
nvmlReturn_t nvmlDeviceGetHandleByPciBusId_v2(const char *pciBusId,
    nvmlDevice_t *device);
nvmlReturn_t nvmlDeviceGetName(nvmlDevice_t device, char *name,
    unsigned int length);
nvmlReturn_t nvmlDeviceGetBrand(nvmlDevice_t device, nvmlBrandType_t *type);
nvmlReturn_t nvmlDeviceGetMemoryInfo(nvmlDevice_t device, nvmlMemory_t *memory);
nvmlReturn_t nvmlDeviceGetUtilizationRates(nvmlDevice_t device,
    nvmlUtilization_t *utilization);

#ifdef __cplusplus
}
#endif

#endif /* __nvml_nvml_h__ */
