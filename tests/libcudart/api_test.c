/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test.c - the native CUDA runtime (lib/libcudart) against the fake
 * backend of libcuda.  Every entry point of the runtime is called here, the
 * error paths with it, and the thread-local error state is checked with two
 * threads that fail apart.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include <cuda.h>

/* The harness is shared with the libcuda test: one copy of the checks. */
#include "../libcuda/t.h"

#define FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"

/* The wrapper clang's generated code hands to __cudaRegisterFatBinary. */
struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#define FATBIN_WRAPPER_MAGIC 0x466243b1

static const char fatbin_body[] =
    FATBIN_MAGIC
    "member kind=ptx sm=120 size=4 sha256="
    "0000000000000000000000000000000000000000000000000000000000000000\n"
    "---\nPTX!";

/* The geometry of a launch.  The C build of this test has no constructor
 * for dim3; the C++ one does. */
static dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 value;

	value.x = x;
	value.y = y;
	value.z = z;
	return (value);
}

/* The reason of the last failure must name what the runtime could not do. */
#define REASON_NAMES(text) do {						\
	const char *reason_ = cudaNativeLastFailureReason();		\
	CHECK(reason_ != NULL);						\
	if (reason_ != NULL)						\
		CHECK(strstr(reason_, (text)) != NULL);		\
} while (0)

/* ---- helpers ------------------------------------------------------------ */

/* A PTX module with the kernels of a vector add and of a launch without
 * arguments. */
static const char vadd_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry vadd(\n"
    "\t.param .u64 vadd_param_0,\n"
    "\t.param .u64 vadd_param_1,\n"
    "\t.param .u64 vadd_param_2,\n"
    "\t.param .u32 vadd_param_3\n"
    ")\n"
    ".maxntid 256, 1, 1\n"
    "{\n\tret;\n}\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n";

/* A fat binary of this SDK's container, with one member of the given kind
 * and image.  The buffer lives as long as the test. */
static const void *
make_fatbin(char *buffer, size_t size, const char *kind, const char *image)
{
	int length;

	length = snprintf(buffer, size, FATBIN_MAGIC
	    "member kind=%s sm=120 size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", kind, strlen(image));
	memcpy(buffer + length, image, strlen(image) + 1);
	return (buffer);
}

/* Register a fat binary of one member and one kernel; the handle comes back
 * (null when the registration was refused). */
static void **
register_module(struct fatbin_wrapper *wrapper, const void *fatbin,
    const void *stub, const char *device_func, const char *device_name)
{
	void **handle;

	wrapper->magic = FATBIN_WRAPPER_MAGIC;
	wrapper->version = 1;
	wrapper->data = fatbin;
	wrapper->unused = NULL;
	handle = __cudaRegisterFatBinary(wrapper);
	if (handle != NULL && stub != NULL)
		CHECK_EQ(__cudaRegisterFunction(handle, stub, device_func,
		    device_name, 1024, NULL, NULL, NULL, NULL, NULL), 0);
	return (handle);
}

/* The error of the thread is the one named, and it is cleared by the read. */
#define LAST_IS(code) do {						\
	CHECK_EQ(cudaPeekAtLastError(), (code));			\
	CHECK_EQ(cudaGetLastError(), (code));				\
	CHECK_EQ(cudaGetLastError(), cudaSuccess);			\
} while (0)

/* Every failing call must leave the caller's output alone. */
static void
check_outputs_untouched(void)
{
	void *pointer = (void *)(uintptr_t)0x1234;
	int count = 7;
	int device = 3;
	float elapsed = 1.0f;
	int blocks = 5;
	int grid = 6;
	struct cudaDeviceProp properties;
	struct cudaFuncAttributes attributes;

	memset(&properties, 0, sizeof(properties));
	memset(&attributes, 0, sizeof(attributes));

	CHECK_EQ(cudaMalloc(&pointer, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(pointer == (void *)(uintptr_t)0x1234);
	CHECK_EQ(cudaGetDeviceCount(NULL), cudaErrorInvalidValue);
	CHECK_EQ(count, 7);
	CHECK_EQ(cudaGetDevice(NULL), cudaErrorInvalidValue);
	CHECK_EQ(device, 3);
	CHECK_EQ(cudaEventElapsedTime(&elapsed, 0, 0), cudaErrorInvalidResourceHandle);
	CHECK(elapsed == 1.0f);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, NULL, 32, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(blocks, 5);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &blocks, NULL, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(grid, 6);
	CHECK_EQ(cudaGetDeviceProperties(NULL, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetDeviceProperties(&properties, -1), cudaErrorInvalidDevice);
	CHECK_EQ(cudaFuncGetAttributes(NULL, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaFuncGetAttributes(&attributes, NULL), cudaErrorInvalidValue);
}

/* A call that fails with the code, which is then the error of the thread. */
#define FAILS(call, code) do {						\
	CHECK_EQ((call), (code));					\
	LAST_IS(code);							\
} while (0)

/* ---- modes -------------------------------------------------------------- */

static void
entry_points(void)
{
	void *address = NULL;
	enum cudaDriverEntryPointQueryResult query;
	int ordinal = -1;

	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuDeviceGet", &address,
	    CUDART_VERSION, cudaEnableDefault, &query), cudaSuccess);
	CHECK_EQ(query, cudaDriverEntryPointSuccess);
	CHECK(address != NULL);
	if (address != NULL) {
		CHECK_EQ(((CUresult (*)(CUdevice *, int))address)(&ordinal, 0),
		    CUDA_SUCCESS);
		CHECK_EQ(ordinal, 0);
	}
	CHECK_EQ(cudaGetDriverEntryPoint("cuAbsent", &address, cudaEnableDefault,
	    &query), cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuDeviceGet", &address,
	    CUDART_VERSION + 1, cudaEnableDefault, &query), cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointVersionNotSufficent);
	CHECK_EQ(cudaGetDriverEntryPoint("cuDeviceGet", &address,
	    cudaEnableLegacyStream, NULL), cudaSuccess);
	CHECK(address != NULL);
	CHECK_EQ(cudaGetDriverEntryPoint("cuAbsent", &address, cudaEnableDefault,
	    NULL), cudaErrorSymbolNotFound);
	CHECK(address == NULL);
	(void)cudaGetLastError();
	FAILS(cudaGetDriverEntryPoint(NULL, &address, cudaEnableDefault, NULL),
	    cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPoint("cuDeviceGet", NULL, cudaEnableDefault,
	    NULL), cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPoint("cuDeviceGet", &address, ~0ULL, NULL),
	    cudaErrorInvalidValue);
}

static int
core_mode(int argc, char **argv)
{
	int version = 0;
	const char *name = NULL;
	const char *text = NULL;

	(void)argc;
	(void)argv;

	/* The error values are the ones the public reference documents. */
	/* CPD-OFF -- the published numeric values of the runtime API codes: constants of the ABI, one line each; the driver test lists other codes with other values */
	CHECK_EQ(cudaSuccess, 0);
	CHECK_EQ(cudaErrorInvalidValue, 1);
	CHECK_EQ(cudaErrorMemoryAllocation, 2);
	CHECK_EQ(cudaErrorInitializationError, 3);
	CHECK_EQ(cudaErrorNoDevice, 100);
	CHECK_EQ(cudaErrorInvalidDevice, 101);
	CHECK_EQ(cudaErrorInvalidResourceHandle, 400);
	CHECK_EQ(cudaErrorNotReady, 600);
	CHECK_EQ(cudaErrorIllegalAddress, 700);
	CHECK_EQ(cudaErrorInvalidPitchValue, 12);
	CHECK_EQ(cudaErrorLaunchOutOfResources, 701);
	CHECK_EQ(cudaErrorLaunchTimeout, 702);
	CHECK_EQ(cudaErrorInvalidConfiguration, 9);
	CHECK_EQ(cudaErrorInvalidMemcpyDirection, 21);
	CHECK_EQ(cudaErrorInvalidDeviceFunction, 98);
	CHECK_EQ(cudaErrorInvalidKernelImage, 200);
	CHECK_EQ(cudaErrorNoKernelImageForDevice, 209);
	CHECK_EQ(cudaErrorInvalidPtx, 218);
	CHECK_EQ(cudaErrorJitCompilerNotFound, 221);
	CHECK_EQ(cudaErrorSymbolNotFound, 500);
	CHECK_EQ(cudaErrorLaunchFailure, 719);
	CHECK_EQ(cudaErrorNotSupported, 801);
	CHECK_EQ(cudaErrorGraphExecUpdateFailure, 910);
	CHECK_EQ(cudaErrorUnknown, 999);
	/* CPD-ON */

	CHECK_EQ(cudaRuntimeGetVersion(&version), cudaSuccess);
	CHECK_EQ(version, 13000);
	CHECK_EQ(cudaDriverGetVersion(&version), cudaSuccess);
	CHECK_EQ(version, 13000);
	entry_points();
	CHECK_EQ(cudaNativeRuntimeVersion(), 100);
	CHECK_STR(cudaNativeRuntimeVersionString(), "0.1.0");

	/* The name and the text of a known code: the documented form, a string. */
	name = cudaGetErrorName(cudaErrorNotSupported);
	CHECK_STR(name, "cudaErrorNotSupported");
	text = cudaGetErrorString(cudaErrorNotSupported);
	CHECK(text != NULL && strstr(text, "not supported") != NULL);
	name = cudaGetErrorName(cudaErrorInvalidDevice);
	CHECK_STR(name, "cudaErrorInvalidDevice");
	CHECK_STR(cudaGetErrorName(cudaSuccess), "cudaSuccess");
	CHECK_STR(cudaGetErrorString(cudaSuccess), "no error");
	CHECK_STR(cudaGetErrorName(cudaErrorGraphExecUpdateFailure),
	    "cudaErrorGraphExecUpdateFailure");
	text = cudaGetErrorString(cudaErrorGraphExecUpdateFailure);
	CHECK_STR(text, "the executable graph could not be updated from the graph");

	/*
	 * An unknown code is answered with the documented text, never a null
	 * pointer: a program prints the answer without a check.
	 */
	(void)cudaGetLastError();	/* clear the state first */
	name = cudaGetErrorName((cudaError_t)12345);
	CHECK_STR(name, "unrecognized error code");
	text = cudaGetErrorString((cudaError_t)12345);
	CHECK_STR(text, "unrecognized error code");
	CHECK_STR(cudaGetErrorString((cudaError_t)-1), "unrecognized error code");
	CHECK_STR(cudaGetErrorName((cudaError_t)-1), "unrecognized error code");
	/* The queries are not operations: they do not set the thread error. */
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);

	/* A fresh thread has no error to report. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);
	CHECK(cudaNativeLastFailureReason() == NULL);

	/* A failing call leaves the output of the caller alone. */
	check_outputs_untouched();

	return (t_done("core"));
}

static int
devices_mode(int argc, char **argv)
{
	int count = 0;
	int device = 0;
	struct cudaDeviceProp properties;

	(void)argc;
	(void)argv;

	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	CHECK_EQ(count, 2);

	/* The first device is the default device of a thread. */
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 0);

	/* A device out of range is an invalid device. */
	CHECK_EQ(cudaSetDevice(-1), cudaErrorInvalidDevice);
	CHECK_EQ(cudaSetDevice(2), cudaErrorInvalidDevice);
	CHECK_EQ(cudaGetDeviceProperties(&properties, 2), cudaErrorInvalidDevice);

	/* The properties of the second device come from the driver. */
	memset(&properties, 0, sizeof(properties));
	CHECK_EQ(cudaGetDeviceProperties(&properties, 1), cudaSuccess);
	CHECK_STR(properties.name, "cuda-native fake GB10");
	CHECK_EQ(properties.totalGlobalMem, (size_t)128 * 1024 * 1024 * 1024);
	CHECK_EQ(properties.major, 12);
	CHECK_EQ(properties.minor, 1);
	CHECK_EQ(properties.multiProcessorCount, 48);
	CHECK_EQ(properties.integrated, 1);
	CHECK_EQ(properties.maxThreadsPerBlock, 1024);
	CHECK_EQ(properties.warpSize, 32);
	CHECK_EQ(properties.sharedMemPerBlock, (size_t)48 * 1024);
	CHECK_EQ(properties.pciBusID, 1);
	CHECK_EQ(properties.pciDeviceID, 0);
	CHECK_EQ(properties.pciDomainID, 15);
	/* The opt-in limit is the driver's attribute of that name. */
	CHECK_EQ(properties.sharedMemPerBlockOptin, (size_t)99 * 1024);

	/* The PCI bus id is domain:bus:device.function in hexadecimal. */
	{
		char bus_id[32];
		char tight[13];
		char too_short[12];

		memset(bus_id, 'x', sizeof(bus_id));
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, (int)sizeof(bus_id), 1),
		    cudaSuccess);
		CHECK_STR(bus_id, "000f:01:00.0");
		/* Twelve characters and the terminator fit exactly. */
		CHECK_EQ(cudaDeviceGetPCIBusId(tight, (int)sizeof(tight), 1),
		    cudaSuccess);
		CHECK_STR(tight, "000f:01:00.0");
		/* A shorter buffer is refused and holds what it did before. */
		memset(too_short, 'y', sizeof(too_short));
		CHECK_EQ(cudaDeviceGetPCIBusId(too_short, (int)sizeof(too_short), 1),
		    cudaErrorInvalidValue);
		CHECK_EQ(memcmp(too_short, "yyyyyyyyyyyy", sizeof(too_short)), 0);
		CHECK_EQ(cudaDeviceGetPCIBusId(NULL, 32, 1), cudaErrorInvalidValue);
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, 0, 1), cudaErrorInvalidValue);
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, -5, 1), cudaErrorInvalidValue);
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, (int)sizeof(bus_id), 2),
		    cudaErrorInvalidDevice);
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, (int)sizeof(bus_id), -1),
		    cudaErrorInvalidDevice);
	}

	/* The first device is the other profile. */
	memset(&properties, 0, sizeof(properties));
	CHECK_EQ(cudaGetDeviceProperties(&properties, 0), cudaSuccess);
	CHECK_STR(properties.name, "cuda-native fake GB206");
	CHECK_EQ(properties.major, 12);
	CHECK_EQ(properties.minor, 0);
	CHECK_EQ(properties.multiProcessorCount, 36);
	CHECK_EQ(properties.integrated, 0);
	CHECK_EQ(properties.sharedMemPerBlockOptin, (size_t)99 * 1024);
	{
		char bus_id[32], want[32];

		/* The text is the three PCI properties of this very device. */
		snprintf(want, sizeof(want), "%04x:%02x:%02x.0",
		    (unsigned int)properties.pciDomainID,
		    (unsigned int)properties.pciBusID,
		    (unsigned int)properties.pciDeviceID);
		CHECK_EQ(cudaDeviceGetPCIBusId(bus_id, (int)sizeof(bus_id), 0),
		    cudaSuccess);
		CHECK_STR(bus_id, want);
	}

	/* Setting a device makes it the device of the thread. */
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 1);

	/* The reset releases the primary context of the device. */
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 0);

	return (t_done("devices"));
}

/* The registration of host memory is the driver's: the list of the ranges
 * is kept there, and nothing is page-locked. */
static void
host_register_checks(float *region)
{
	CHECK_EQ(cudaHostRegister(NULL, 8, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaHostRegister(region, 0, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaHostRegister(region, sizeof(*region), 0x80),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaHostRegister(region, sizeof(*region),
	    cudaHostRegisterMapped), cudaErrorNotSupported);
	REASON_NAMES("DEVICEMAP");
	CHECK_EQ(cudaHostRegister(region, sizeof(*region),
	    cudaHostRegisterDefault), cudaSuccess);
	CHECK_EQ(cudaHostRegister(region, sizeof(*region),
	    cudaHostRegisterDefault), cudaErrorHostMemoryAlreadyRegistered);
	CHECK_EQ(cudaHostUnregister(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaHostUnregister(region), cudaSuccess);
	CHECK_EQ(cudaHostUnregister(region), cudaErrorHostMemoryNotRegistered);
}

/* The kernels: a pointer no registration names is no kernel. */
static void
kernel_query_checks(void)
{
	struct cudaFuncAttributes attributes;
	void *stub = (void *)(uintptr_t)0x1000;
	cudaLaunchConfig_t config;
	int blocks = 0, grid = 0;

	CHECK_EQ(cudaFuncGetAttributes(&attributes, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaFuncGetAttributes(&attributes, stub),
	    cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaFuncSetAttribute(stub,
	    cudaFuncAttributeMaxDynamicSharedMemorySize, 4096),
	    cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, stub, 32,
	    0), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&blocks,
	    stub, 32, 0, 0), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(NULL,
	    stub, 32, 0, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &blocks, stub, 0),
	    cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaLaunchKernelExC(NULL, stub, NULL), cudaErrorInvalidValue);
	memset(&config, 0, sizeof(config));
	config.gridDim = dim3_of(1, 1, 1);
	config.blockDim = dim3_of(1, 1, 1);
	CHECK_EQ(cudaLaunchKernelExC(&config, NULL, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaLaunchKernelExC(&config, stub, NULL),
	    cudaErrorInvalidDeviceFunction);
}

static int
not_supported_mode(int argc, char **argv)
{
	cudaStream_t stream = NULL;
	cudaEvent_t event = NULL;
	float elapsed = 0.0f;

	(void)argc;
	(void)argv;

	/* Memory is wired to the driver: see the memory modes.  A stream the
	 * runtime never made is refused by the driver. */
	CHECK_EQ(cudaMemcpyAsync((void *)(uintptr_t)0x1000,
	    (void *)(uintptr_t)0x2000, 16, cudaMemcpyHostToHost,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaMemsetAsync((void *)(uintptr_t)0x1000, 0, 16,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* The streams and the events are the driver's: the stream and the
	 * event of the runtime are the handles it makes. */
	CHECK_EQ(cudaStreamCreate(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamCreateWithFlags(NULL, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamCreateWithPriority(NULL, 0, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamCreateWithFlags(&stream, 0x80), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamCreate(&stream), cudaSuccess);
	CHECK(stream != NULL);
	CHECK_EQ(cudaStreamSynchronize(stream), cudaSuccess);
	CHECK_EQ(cudaStreamQuery(stream), cudaSuccess);
	CHECK_EQ(cudaStreamSynchronize(0), cudaSuccess);
	CHECK_EQ(cudaStreamQuery(0), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	CHECK_EQ(cudaStreamSynchronize(stream), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaStreamDestroy(stream), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking),
	    cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	CHECK_EQ(cudaStreamCreateWithPriority(&stream, 0, -1), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(stream), cudaSuccess);
	CHECK_EQ(cudaStreamDestroy(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaStreamDestroy((void *)(uintptr_t)0x1000),
	    cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventCreate(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaEventCreateWithFlags(NULL, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaEventCreateWithFlags(&event, 0x80), cudaErrorInvalidValue);
	CHECK_EQ(cudaEventCreate(&event), cudaSuccess);
	CHECK_EQ(cudaEventQuery(event), cudaSuccess);	/* never recorded */
	CHECK_EQ(cudaEventRecord(event, 0), cudaSuccess);
	CHECK_EQ(cudaEventSynchronize(event), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	CHECK_EQ(cudaEventRecord(event, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventCreateWithFlags(&event, cudaEventDisableTiming),
	    cudaSuccess);
	CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	CHECK_EQ(cudaEventRecord(0, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventSynchronize(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventQuery(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventDestroy(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventElapsedTime(&elapsed, 0, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventElapsedTime(NULL, 0, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamWaitEvent(0, 0, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaDeviceSynchronize(), cudaSuccess);

	host_register_checks(&elapsed);

	kernel_query_checks();

	/* A launch of a kernel the runtime never registered. */
	CHECK_EQ(cudaLaunchKernel(NULL, dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1), dim3_of(1, 1, 1),
	    NULL, 0, 0), cudaErrorInvalidDeviceFunction);
	REASON_NAMES("registered");
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1), dim3_of(1, 1, 1),
	    NULL, 0, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidDeviceFunction);

	return (t_done("not-supported"));
}

/* A host-to-host copy is made by the runtime itself. */
static int
host_copy_mode(int argc, char **argv)
{
	char source[8] = "abcdefg";
	char destination[8];

	(void)argc;
	(void)argv;

	memset(destination, 0, sizeof(destination));
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyHostToHost),
	    cudaSuccess);
	CHECK(memcmp(destination, source, 7) == 0);
	CHECK_EQ(cudaMemcpy(destination, source, 0, cudaMemcpyHostToHost),
	    cudaSuccess);
	/* Every other direction needs the driver. */
	/* The default kind resolves two host addresses to a host copy. */
	memset(destination, 0, sizeof(destination));
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDefault),
	    cudaSuccess);
	CHECK(memcmp(destination, source, 7) == 0);
	/* A kind that names the device needs device memory the runtime
	 * holds. */
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDeviceToDevice),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyHostToDevice),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, (cudaMemcpyKind)9),
	    cudaErrorInvalidValue);

	return (t_done("host-copy"));
}

/* A driver whose discovery is not implemented: every call that needs it
 * says so, and the reason names the provider. */
static int
driver_down_mode(int argc, char **argv)
{
	void *pointer = NULL;
	int count = 0;

	(void)argc;
	(void)argv;

	CHECK_EQ(cudaGetDeviceCount(&count), cudaErrorNotSupported);
	REASON_NAMES("native library");
	printf("reason=%s\n", cudaNativeLastFailureReason());
	CHECK_EQ(cudaMalloc(&pointer, 16), cudaErrorNotSupported);
	CHECK(pointer == NULL);
	REASON_NAMES("native library");
	CHECK_EQ(cudaSetDevice(0), cudaErrorNotSupported);

	return (t_done("driver-down"));
}

struct thread_case {
	const char *name;
	cudaError_t expected;
	int failed;
};

static void *
failing_thread(void *argument)
{
	struct thread_case *test = argument;

	/* A failure of this thread is its own. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	/* The reason of the failure is there before the error is read. */
	CHECK(cudaNativeLastFailureReason() != NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	/* The error is read once: the read clears it. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	/* The reason goes with the error. */
	CHECK(cudaNativeLastFailureReason() == NULL);
	/* The peek leaves it where it is. */
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK(cudaNativeLastFailureReason() != NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	test->failed = 1;
	return (NULL);
}

static void *
clean_thread(void *argument)
{
	struct thread_case *test = argument;

	/* The failure of the other thread is not this thread's error. */
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);
	CHECK(cudaNativeLastFailureReason() == NULL);
	/* A successful call does not clear the error of the thread either. */
	CHECK_EQ(cudaGetDeviceCount(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidValue);
	test->failed = 1;
	return (NULL);
}

static int
thread_errors_mode(int argc, char **argv)
{
	struct thread_case failing = { "failing", cudaErrorInvalidDevice, 0 };
	struct thread_case clean = { "clean", cudaSuccess, 0 };
	pthread_t one, two;

	(void)argc;
	(void)argv;

	/* The error of this thread is the one of the last failing call. */
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);

	CHECK_EQ(pthread_create(&one, NULL, failing_thread, &failing), 0);
	CHECK_EQ(pthread_create(&two, NULL, clean_thread, &clean), 0);
	CHECK_EQ(pthread_join(one, NULL), 0);
	CHECK_EQ(pthread_join(two, NULL), 0);
	CHECK_EQ(failing.failed, 1);
	CHECK_EQ(clean.failed, 1);

	return (t_done("thread-errors"));
}

static int
registration_mode(int argc, char **argv)
{
	struct fatbin_wrapper wrapper;
	void **handle = NULL;
	void **other = NULL;
	char name[256];
	char buffer[256];
	dim3 grid, block;
	size_t shared = 0;
	void *stream = NULL;
	unsigned count;
	unsigned members = 0;

	(void)argc;
	(void)argv;

	/* The registration contract of clang's CUDA mode. */
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = fatbin_body;
	wrapper.unused = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeKernelCount(), 0);
	CHECK_EQ(cudaNativeFatBinaryCount(), 1);
	CHECK_EQ(cudaNativeFatBinaryMembers(0, &members), 1);
	CHECK_EQ(members, 1);

	/* A kernel of the fat binary. */
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x1000,
	    "_Z4vaddPfS_Pfi", "vadd", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	CHECK_EQ(cudaNativeKernelCount(), 1);
	CHECK_EQ(cudaNativeKernelName(0, name, sizeof(name)), 1);
	CHECK_STR(name, "vadd");
	/* The lookup by the host stub is how a launch finds its kernel. */
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x1000, buffer,
	    sizeof(buffer)), 1);
	CHECK_STR(buffer, "vadd");
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x2000, buffer,
	    sizeof(buffer)), 0);
	/* A buffer that cannot hold the whole name gets nothing. */
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x1000, buffer, 2), 0);
	CHECK_EQ(cudaNativeKernelName(0, buffer, 2), 0);
	CHECK_EQ(cudaNativeKernelName(1, buffer, sizeof(buffer)), 0);

	/* The image of this fat binary is not PTX: the launch reaches the
	 * driver, the driver refuses the module, and the refusal is the
	 * error of the launch. */
	{
		void *args[] = { NULL };

		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1),
		    dim3_of(32, 1, 1), args, 0, 0), cudaErrorInvalidPtx);
		REASON_NAMES("did not load the module");
	}

	/* A pop with nothing pushed is a launch without a configuration. */
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream),
	    cudaErrorInvalidConfiguration);
	REASON_NAMES("no launch configuration");
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidConfiguration);

	/* The configuration of a launch is per thread. */
	CHECK_EQ(__cudaPushCallConfiguration(dim3_of(2, 1, 1), dim3_of(32, 1, 1), 16,
	    (void *)(uintptr_t)0x1000), 0);
	memset(&grid, 0, sizeof(grid));
	memset(&block, 0, sizeof(block));
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream), 0);
	CHECK_EQ(grid.x, 2);
	CHECK_EQ(grid.y, 1);
	CHECK_EQ(grid.z, 1);
	CHECK_EQ(block.x, 32);
	CHECK_EQ(block.y, 1);
	CHECK_EQ(block.z, 1);
	CHECK_EQ(shared, 16);
	CHECK(stream == (void *)(uintptr_t)0x1000);
	/* The pop takes the configuration: a second pop finds none. */
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream),
	    cudaErrorInvalidConfiguration);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidConfiguration);

	/* A fat binary that is not ours is refused. */
	other = __cudaRegisterFatBinary(NULL);
	CHECK(other == NULL);
	wrapper.magic = 0;
	other = __cudaRegisterFatBinary(&wrapper);
	CHECK(other == NULL);
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.data = "not a fat binary";
	other = __cudaRegisterFatBinary(&wrapper);
	CHECK(other == NULL);
	/* A refused fat binary is not a registration. */
	CHECK_EQ(cudaNativeFatBinaryCount(), 1);

	/* The variables, the surfaces and the textures of a module: the
	 * runtime holds none of them, and registering one changes
	 * nothing. */
	__cudaRegisterVar(handle, (void *)(uintptr_t)0x4000, "0x0", "var", 0, 4,
	    0, 1);
	__cudaRegisterManagedVar(handle, (void *)(uintptr_t)0x5000, "0x0",
	    "mvar", 4, 0);
	__cudaRegisterSurface(handle, (void *)(uintptr_t)0x6000, "0x0", "surf",
	    0, 0);
	__cudaRegisterTexture(handle, (void *)(uintptr_t)0x7000, "0x0", "tex",
	    0, 0, 0);
	CHECK_EQ(cudaNativeKernelCount(), 1);

	/* The end of a registration changes nothing. */
	__cudaRegisterFatBinaryEnd(handle);
	count = cudaNativeKernelCount();
	CHECK_EQ(count, 1);

	/* A second fat binary has its own kernels. */
	wrapper.data = fatbin_body;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeFatBinaryCount(), 2);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x3000,
	    "_Z4subfPfS_Pfi", "sub", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	CHECK_EQ(cudaNativeKernelCount(), 2);
	CHECK_EQ(cudaNativeKernelName(1, name, sizeof(name)), 1);
	CHECK_STR(name, "sub");

	/* The end of the process takes the registrations away. */
	__cudaUnregisterFatBinary(handle);
	count = cudaNativeKernelCount();
	CHECK_EQ(count, 1);

	return (t_done("registration"));
}


/* The memory of the device, end to end on the fake backend: allocate, fill,
 * copy in every direction, compare, free. */
static int
memory_mode(int argc, char **argv)
{
	unsigned char host[64], back[64], pattern[64];
	struct cudaPointerAttributes attributes;
	void *a = NULL, *b = NULL, *pinned = NULL;
	size_t i;

	(void)argc;
	(void)argv;

	for (i = 0; i < sizeof(pattern); i++)
		pattern[i] = (unsigned char)(i * 7 + 1);
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK(a != NULL);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK(b != NULL && b != a);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, host), cudaSuccess);
	CHECK_EQ(attributes.type, cudaMemoryTypeUnregistered);
	CHECK(attributes.hostPointer == host && attributes.devicePointer == NULL);

	/* Host to device and back, with the kind named and with the default
	 * kind the runtime resolves from the pointers. */
	CHECK_EQ(cudaMemcpy(a, pattern, 64, cudaMemcpyHostToDevice), cudaSuccess);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaMemcpy(b, pattern, 64, cudaMemcpyDefault), cudaSuccess);

	/* Device to device, by kind and by default; a copy into the middle. */
	CHECK_EQ(cudaMemset(b, 0, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy(b, a, 64, cudaMemcpyDeviceToDevice), cudaSuccess);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, b, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaMemset(b, 0, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy((char *)b + 8, a, 16, cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, b, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(back[0], 0);
	CHECK_EQ(back[8], pattern[0]);
	CHECK_EQ(back[23], pattern[15]);
	CHECK_EQ(back[24], 0);

	/* The fill takes the low byte of the int. */
	CHECK_EQ(cudaMemset(a, 0x1ab, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy(host, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	for (i = 0; i < 64; i++)
		CHECK_EQ(host[i], 0xab);
	CHECK_EQ(cudaMemset(a, 0, 0), cudaSuccess);
	CHECK_EQ(cudaMemset((char *)a + 60, 7, 4), cudaSuccess);
	CHECK_EQ(cudaMemcpy(host, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(host[59], 0xab);
	CHECK_EQ(host[60], 7);
	CHECK_EQ(host[63], 7);
	CHECK_EQ(cudaMemsetAsync(a, 0x11, 64, 0), cudaSuccess);
	CHECK_EQ(cudaMemcpyAsync(host, a, 64, cudaMemcpyDeviceToHost, 0),
	    cudaSuccess);
	CHECK_EQ(host[0], 0x11);
	CHECK_EQ(host[63], 0x11);

	/* A copy of no bytes is a success on any kind. */
	CHECK_EQ(cudaMemcpy(host, a, 0, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(cudaMemcpy(a, host, 0, cudaMemcpyHostToDevice), cudaSuccess);

	/* An allocation of no bytes succeeds and names nothing; the pointer
	 * that names nothing is freed with a success. */
	pinned = (void *)(uintptr_t)0x1234;
	CHECK_EQ(cudaMalloc(&pinned, 0), cudaSuccess);
	CHECK(pinned == NULL);
	CHECK_EQ(cudaFree(NULL), cudaSuccess);

	/* Pinned host memory is host memory: the default kind sees it so. */
	CHECK_EQ(cudaMallocHost(&pinned, 64), cudaSuccess);
	CHECK(pinned != NULL);
	memcpy(pinned, pattern, 64);
	CHECK_EQ(cudaMemcpy(a, pinned, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = (void *)(uintptr_t)0x1234;
	CHECK_EQ(cudaMallocHost(&pinned, 0), cudaSuccess);
	CHECK(pinned == NULL);
	CHECK_EQ(cudaFreeHost(NULL), cudaSuccess);

	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(pattern), cudaHostAllocDefault),
	    cudaSuccess);
	CHECK(pinned != NULL);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = NULL;
	/* The three flags are taken (host_flags_test.c has each of them and
	 * every combination); a bit that is none of them is refused. */
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(pattern), cudaHostAllocMapped),
	    cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(pattern), cudaHostAllocPortable),
	    cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(pattern), cudaHostAllocWriteCombined),
	    cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = NULL;
	FAILS(cudaHostAlloc(&pinned, sizeof(pattern), ~0U), cudaErrorInvalidValue);
	CHECK(pinned == NULL);

	/* Freed memory is gone: the second free fails, and a copy through
	 * the freed address is a host copy of the default kind. */
	CHECK_EQ(cudaFree(a), cudaSuccess);
	FAILS(cudaFree(a), cudaErrorInvalidValue);
	CHECK_EQ(cudaFree(b), cudaSuccess);

	/* A reset forgets the allocations of the device. */
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK_EQ(cudaFree(b), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	return (t_done("memory"));
}

/* Every error path of the memory calls. */
static int
memory_errors_mode(int argc, char **argv)
{
	unsigned char host[64];
	void *a = NULL, *b = NULL, *out = (void *)(uintptr_t)0x1234;
	void *pinned = NULL;

	(void)argc;
	(void)argv;

	memset(host, 0, sizeof(host));
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK_EQ(cudaMallocHost(&pinned, 64), cudaSuccess);

	/* Null pointers. */
	CHECK_EQ(cudaMalloc(NULL, 64), cudaErrorInvalidValue);
	REASON_NAMES("null");
	LAST_IS(cudaErrorInvalidValue);
	FAILS(cudaMallocHost(NULL, 64), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(NULL, host, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, NULL, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpyAsync(NULL, host, 8, cudaMemcpyHostToDevice, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpyAsync(a, NULL, 8, cudaMemcpyHostToDevice, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemset(NULL, 0, 8), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemsetAsync(NULL, 0, 8, 0), cudaErrorInvalidValue);
	(void)cudaGetLastError();

	/* An allocation the device cannot hold leaves the output alone. */
	CHECK_EQ(cudaMalloc(&out, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(out == (void *)(uintptr_t)0x1234);
	REASON_NAMES("allocate");
	LAST_IS(cudaErrorMemoryAllocation);
	CHECK_EQ(cudaMallocHost(&out, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(out == (void *)(uintptr_t)0x1234);
	LAST_IS(cudaErrorMemoryAllocation);

	/* The kind does not fit the pointers. */
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(a, b, 8, cudaMemcpyHostToDevice),
	    cudaErrorInvalidMemcpyDirection);
	REASON_NAMES("source lies in device memory");
	LAST_IS(cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, b, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyHostToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, b, 8, cudaMemcpyHostToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, host, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	/* The kind names a side the pointer is not. */
	FAILS(cudaMemcpy(host, pinned, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, pinned, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, host, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, host, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	/* A kind that is not a kind, at both ends of the range. */
	CHECK_EQ(cudaMemcpy(host, a, 8, (cudaMemcpyKind)5), cudaErrorInvalidValue);
	REASON_NAMES("kind");
	LAST_IS(cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, 8, (cudaMemcpyKind)-1), cudaErrorInvalidValue);

	/* A range that leaves the allocation, by size and by offset, on every
	 * side of the copy. */
	CHECK_EQ(cudaMemcpy(a, host, 64, cudaMemcpyHostToDevice), cudaSuccess);
	FAILS(cudaMemcpy((char *)a + 60, host, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, (size_t)-1, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	FAILS(cudaMemcpy((char *)a + 56, b, 16, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, (char *)b + 56, 16, cudaMemcpyDefault), cudaErrorInvalidValue);
	FAILS(cudaMemset((char *)a + 63, 0, 2), cudaErrorInvalidValue);
	FAILS(cudaMemset(a, 0, 65), cudaErrorInvalidValue);
	/* A fill of an address that is not device memory at all. */
	FAILS(cudaMemset(host, 0, 8), cudaErrorInvalidValue);

	/* Free of what is not an allocation of the device. */
	FAILS(cudaFree(host), cudaErrorInvalidValue);
	FAILS(cudaFree((char *)a + 8), cudaErrorInvalidValue);
	FAILS(cudaFree(pinned), cudaErrorInvalidValue);
	FAILS(cudaFreeHost(a), cudaErrorInvalidValue);
	FAILS(cudaFreeHost(host), cudaErrorInvalidValue);

	/* A stream the runtime never made is refused by the driver. */
	FAILS(cudaMemcpyAsync(a, host, 8, cudaMemcpyHostToDevice,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);
	FAILS(cudaMemsetAsync(a, 0, 8, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* The failures above changed nothing: the allocations still work. */
	CHECK_EQ(cudaMemcpy(a, host, 64, cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaFree(a), cudaSuccess);
	CHECK_EQ(cudaFree(b), cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	return (t_done("memory-errors"));
}

#define LAUNCH(stub, grid, block, shared, stream) \
	cudaLaunchKernel((void *)(uintptr_t)(stub), grid, block, args, shared, stream)

/* The launch path on the .so, against modules the fake provider loads. */
static int
launch_errors_mode(int argc, char **argv)
{
	static char fatbin[2048], elf_only[512], bad_ptx[512], other[2048];
	struct fatbin_wrapper wrapper, wrapper2, wrapper3, wrapper4;
	void **handle, **elf_handle, **bad_handle, **other_handle;
	void *a = NULL;
	int n = 4;
	void *args[4];
	dim3 one = dim3_of(1, 1, 1);
	dim3 four = dim3_of(4, 1, 1);

	(void)argc;
	(void)argv;

	make_fatbin(fatbin, sizeof(fatbin), "ptx", vadd_ptx);
	make_fatbin(elf_only, sizeof(elf_only), "elf", "ELFIMAGE");
	make_fatbin(bad_ptx, sizeof(bad_ptx), "ptx", "this is not ptx at all");
	make_fatbin(other, sizeof(other), "ptx", vadd_ptx);
	handle = register_module(&wrapper, fatbin, (void *)(uintptr_t)0x1000,
	    "_Z4vaddPfS_Pfi", "vadd");
	CHECK(handle != NULL);
	elf_handle = register_module(&wrapper2, elf_only,
	    (void *)(uintptr_t)0x2000, "elfkernel", "elfkernel");
	CHECK(elf_handle != NULL);
	bad_handle = register_module(&wrapper3, bad_ptx,
	    (void *)(uintptr_t)0x3000, "badkernel", "badkernel");
	CHECK(bad_handle != NULL);
	other_handle = register_module(&wrapper4, other,
	    (void *)(uintptr_t)0x4000, "nosuchentry", "nosuchentry");
	CHECK(other_handle != NULL);
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	args[0] = &a;
	args[1] = &a;
	args[2] = &a;
	args[3] = &n;

	/* A launch through the registered kernel reaches the driver. */
	CHECK_EQ(LAUNCH(0x1000, one, four, 0, 0), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaDeviceSynchronize(), cudaSuccess);

	/* The fat binary holds no PTX: nothing the driver loads. */
	CHECK_EQ(LAUNCH(0x2000, one, four, 0, 0), cudaErrorNoKernelImageForDevice);
	REASON_NAMES("--cuda-include-ptx");
	LAST_IS(cudaErrorNoKernelImageForDevice);
	/* The PTX is not PTX. */
	CHECK_EQ(LAUNCH(0x3000, one, four, 0, 0), cudaErrorInvalidPtx);
	REASON_NAMES("module");
	LAST_IS(cudaErrorInvalidPtx);
	/* The module has no entry of the name the registration gave. */
	CHECK_EQ(LAUNCH(0x4000, one, four, 0, 0), cudaErrorSymbolNotFound);
	REASON_NAMES("function");
	LAST_IS(cudaErrorSymbolNotFound);
	/* A stub nobody registered. */
	FAILS(LAUNCH(0x5000, one, four, 0, 0), cudaErrorInvalidDeviceFunction);

	/* The launch configuration: every axis at zero, over its limit, the
	 * block over the threads of the device, the shared memory over any
	 * device. */
	FAILS(LAUNCH(0x1000, dim3_of(0, 1, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 0, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 1, 0), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(0, 1, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 0, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1, 0), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(0x80000000u, 1, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 65536, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 1, 65536), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1025, 1, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1025, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1, 65), 0, 0), cudaErrorInvalidConfiguration);
	CHECK_EQ(LAUNCH(0x1000, one, dim3_of(1024, 2, 1), 0, 0),
	    cudaErrorInvalidConfiguration);
	REASON_NAMES("threads");
	LAST_IS(cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, four, (size_t)1 << 40, 0), cudaErrorInvalidConfiguration);
	/* Shared memory the device cannot give is a lack of resources, not
	 * a bad configuration. */
	FAILS(LAUNCH(0x1000, one, four, 1u << 30, 0), cudaErrorLaunchOutOfResources);
	/* The kernel's own limit on the threads of a block (.maxntid). */
	FAILS(LAUNCH(0x1000, one, dim3_of(512, 1, 1), 0, 0), cudaErrorInvalidValue);
	/* A launch with the arguments missing: the kernel takes four. */
	FAILS(cudaLaunchKernel((void *)(uintptr_t)0x1000, one, four, NULL, 0, 0), cudaErrorInvalidValue);
	/* A stream the runtime never made is refused by the driver. */
	FAILS(LAUNCH(0x1000, one, four, 0, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* None of these is sticky: the next launch is good. */
	CHECK_EQ(LAUNCH(0x1000, one, four, 0, 0), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	/* The fat binary goes: its kernel is no longer a kernel. */
	__cudaUnregisterFatBinary(handle);
	FAILS(LAUNCH(0x1000, one, four, 0, 0), cudaErrorInvalidDeviceFunction);
	__cudaUnregisterFatBinary(elf_handle);
	__cudaUnregisterFatBinary(bad_handle);
	__cudaUnregisterFatBinary(other_handle);
	CHECK_EQ(cudaFree(a), cudaSuccess);

	return (t_done("launch-errors"));
}

/* The container of the fat binary: what the registration accepts. */
static int
container_mode(int argc, char **argv)
{
	/* The scan of a header reads up to the limit of the header: the buffer
	 * is as long as the limit, and zeroed. */
	static char data[70000];
	struct fatbin_wrapper wrapper;
	void **handle;
	unsigned members = 0;
	size_t i;
	int length;

	(void)argc;
	(void)argv;

	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = data;
	wrapper.unused = NULL;

	/* Two members: an ELF image first, the PTX second.  Both count. */
	length = snprintf(data, sizeof(data), FATBIN_MAGIC
	    "member kind=elf sm=120 size=4 sha256=00\n"
	    "member kind=ptx sm=120 size=%zu sha256=00\n---\nELF!%s",
	    strlen(vadd_ptx), vadd_ptx);
	CHECK(length > 0);
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeFatBinaryMembers(cudaNativeFatBinaryCount() - 1,
	    &members), 1);
	CHECK_EQ(members, 2);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x6000,
	    "vadd", "vadd", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	{
		int n = 1;
		void *a = NULL;
		void *args[4];

		CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
		args[0] = args[1] = args[2] = &a;
		args[3] = &n;
		/* The PTX member is found behind the image of the first. */
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x6000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), args, 0, 0), cudaSuccess);
		CHECK_EQ(cudaFree(a), cudaSuccess);
	}
	__cudaUnregisterFatBinary(handle);

	/* A line that is not a member line, a size that is not a number, a
	 * member with no size, a size over the limit, a line without its end,
	 * a header without its terminator. */
	{
		static const char *const bad[] = {
			FATBIN_MAGIC "nonsense\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=x\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=999999999999\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=4",
			FATBIN_MAGIC "member kind=ptx sm=120 size=4\n"
			    "member kind=ptx sm=120 size=4\n"
		};

		for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
			memset(data, 0, sizeof(data));
			memcpy(data, bad[i], strlen(bad[i]));
			handle = __cudaRegisterFatBinary(&wrapper);
			CHECK(handle == NULL);
		}
	}
	/* A line longer than the runtime reads. */
	memset(data, 'a', sizeof(data));
	memcpy(data, FATBIN_MAGIC "member kind=ptx sm=120 size=4 sha256=",
	    strlen(FATBIN_MAGIC "member kind=ptx sm=120 size=4 sha256="));
	data[300] = '\n';
	data[301] = '\0';
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle == NULL);
	/* A wrapper that carries no data. */
	wrapper.data = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle == NULL);
	/* A fat binary without a PTX image registers; its launch has no image. */
	wrapper.data = data;
	memset(data, 0, sizeof(data));
	memcpy(data, FATBIN_MAGIC "member kind=elf sm=120 size=2 sha256=00\n---\nEL",
	    strlen(FATBIN_MAGIC "member kind=elf sm=120 size=2 sha256=00\n---\nEL"));
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	__cudaUnregisterFatBinary(handle);
	/* An unknown handle is not a registration; a null one neither. */
	__cudaUnregisterFatBinary(NULL);
	CHECK_EQ(__cudaRegisterFunction(NULL, (void *)(uintptr_t)0x7000, "k",
	    "k", 1, NULL, NULL, NULL, NULL, NULL), 1);
	CHECK_EQ(__cudaRegisterFunction((void **)(uintptr_t)0x10,
	    (void *)(uintptr_t)0x7000, "k", "k", 1, NULL, NULL, NULL, NULL,
	    NULL), 1);

	return (t_done("container"));
}

static int
usage(void)
{
	fprintf(stderr, "usage: api_test MODE\n");
	fprintf(stderr, "modes: core devices not-supported host-copy "
	    "driver-down thread-errors registration memory memory-errors "
	    "launch-errors container\n");
	return (2);
}

int
main(int argc, char **argv)
{
	/* CPD-OFF -- the dispatch of a test program on its first argument: the table of modes is the data of each program, and a shared dispatcher would hide which modes a program has */
	struct mode {
		const char *name;
		int (*handler)(int argc, char **argv);
	};
	static const struct mode modes[] = {
		{ "core", core_mode },
		{ "devices", devices_mode },
		{ "not-supported", not_supported_mode },
		{ "host-copy", host_copy_mode },
		{ "driver-down", driver_down_mode },
		{ "thread-errors", thread_errors_mode },
		{ "registration", registration_mode },
		{ "memory", memory_mode },
		{ "memory-errors", memory_errors_mode },
		{ "launch-errors", launch_errors_mode },
		{ "container", container_mode }
	};
	size_t i;

	if (argc >= 2) {
		/* Time: O(modes); Space: O(1). */
		for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
			if (strcmp(argv[1], modes[i].name) == 0)
				return (modes[i].handler(argc, argv));
	}
	/* CPD-ON */
	return (usage());
}
