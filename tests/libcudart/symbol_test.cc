/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Public Runtime C++ symbol calls through the clang registration contract.
 */
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <cuda_runtime.h>

#include "../libcuda/t.h"

namespace {

#define FAILS(call, code) do {				\
	CHECK_EQ((call), (code));			\
	CHECK_EQ(cudaGetLastError(), (code));		\
} while (0)

/* CUDA-native stub-fat-binary fixture and the clang wrapper ABI. */
enum { WrapperMagic = 0x466243b1, WrapperVersion = 1, ContainerCapacity = 512 };
enum { DefinedInModule };

struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

struct symbol_value {
	uint32_t head;
	uint32_t tail;
};

/* Both loaded modules define counter. The second tests name isolation. */
static const char ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .global .u32 counter[2];\n"
    ".visible .const .u32 table[2];\n"
    ".visible .entry fixture_entry()\n{\n\tret;\n}\n";

static const char container_header[] =
    "CUDA-NATIVE-STUB-FATBIN 1\n"
    "member kind=ptx sm=120 size=%zu sha256="
    "0000000000000000000000000000000000000000000000000000000000000000\n"
    "---\n%s";

constexpr size_t tail_offset = offsetof(symbol_value, tail);
constexpr symbol_value first_input = { .head = 11, .tail = 29 };
constexpr symbol_value second_input = { .head = 73, .tail = 89 };
constexpr uint32_t tail_update = 97;

static void
register_symbol(void **module, symbol_value &shadow, const char *name,
    bool constant)
{
	__cudaRegisterVar(module, &shadow, name, name, DefinedInModule,
	    sizeof(shadow), constant, !constant);
}

static void
check_transfers(symbol_value &first, symbol_value &second, symbol_value &table)
{
	void *first_address = nullptr;
	void *second_address = nullptr;
	void *constant_address = nullptr;
	symbol_value result = {};

	CHECK_EQ(cudaGetSymbolAddress(&first_address, first), cudaSuccess);
	CHECK_EQ(cudaGetSymbolAddress(&second_address, second), cudaSuccess);
	CHECK_EQ(cudaGetSymbolAddress(&constant_address, table), cudaSuccess);
	CHECK(first_address != nullptr);
	CHECK(second_address != nullptr && second_address != first_address);
	CHECK(constant_address != nullptr && constant_address != first_address);
	if (first_address == nullptr || second_address == nullptr)
		return;

	/* C++ defaults exercise the ordinary host-to-device and reverse calls. */
	CHECK_EQ(cudaMemcpyToSymbol(first, &first_input, sizeof(first_input)),
	    cudaSuccess);
	CHECK_EQ(cudaMemcpyToSymbol(second, &second_input, sizeof(second_input)),
	    cudaSuccess);
	CHECK_EQ(cudaMemcpyToSymbol(first, &tail_update, sizeof(tail_update),
	    tail_offset, cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpyFromSymbol(&result, first, sizeof(result)),
	    cudaSuccess);
	CHECK_EQ(result.head, first_input.head);
	CHECK_EQ(result.tail, tail_update);
	CHECK_EQ(cudaMemcpyFromSymbol(&result, second, sizeof(result)),
	    cudaSuccess);
	CHECK_EQ(result.head, second_input.head);
	CHECK_EQ(result.tail, second_input.tail);

	/* Returned symbol addresses are device endpoints even without cudaMalloc. */
	CHECK_EQ(cudaMemcpyToSymbol(second, first_address, sizeof(result), 0,
	    cudaMemcpyDeviceToDevice), cudaSuccess);
	CHECK_EQ(cudaMemcpyFromSymbol(&result, second, sizeof(result), 0,
	    cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(result.head, first_input.head);
	CHECK_EQ(result.tail, tail_update);

	CHECK_EQ(cudaMemcpyToSymbol(table, &second_input, sizeof(second_input)),
	    cudaSuccess);
	CHECK_EQ(cudaMemcpyFromSymbol(first_address, table, sizeof(result), 0,
	    cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpyFromSymbol(&result, first, sizeof(result)),
	    cudaSuccess);
	CHECK_EQ(result.head, second_input.head);
	CHECK_EQ(result.tail, second_input.tail);
}

static void
check_refusals(symbol_value &known, symbol_value &unknown)
{
	symbol_value result = second_input;
	void *address = &result;
	size_t bytes = SIZE_MAX;

	FAILS(cudaGetSymbolSize(nullptr, known), cudaErrorInvalidValue);
	FAILS(cudaGetSymbolSize(&bytes, unknown), cudaErrorInvalidSymbol);
	CHECK_EQ(bytes, SIZE_MAX);
	FAILS(cudaGetSymbolAddress(&address, unknown), cudaErrorInvalidSymbol);
	CHECK(address == &result);
	FAILS(cudaMemcpyToSymbol(unknown, &first_input, sizeof(first_input)),
	    cudaErrorInvalidSymbol);
	FAILS(cudaMemcpyFromSymbol(&result, unknown, sizeof(result)),
	    cudaErrorInvalidSymbol);

	FAILS(cudaMemcpyToSymbol(known, nullptr, sizeof(first_input)),
	    cudaErrorInvalidValue);
	FAILS(cudaMemcpyFromSymbol(nullptr, known, sizeof(result)),
	    cudaErrorInvalidValue);
	FAILS(cudaMemcpyToSymbol(known, &first_input, sizeof(first_input), 0,
	    cudaMemcpyDeviceToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpyFromSymbol(&result, known, sizeof(result), 0,
	    cudaMemcpyHostToDevice), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpyToSymbol(known, &first_input, sizeof(first_input),
	    tail_offset), cudaErrorInvalidValue);
	FAILS(cudaMemcpyFromSymbol(&result, known, sizeof(result), SIZE_MAX),
	    cudaErrorInvalidValue);
	CHECK_EQ(result.head, second_input.head);
	CHECK_EQ(result.tail, second_input.tail);
}

/* Each Runtime symbol call refuses with the startup error and leaves its outputs. */
static int
check_startup_failure(cudaError_t expected, const char *name)
{
	/* Static: the container reader accepts only memory of a loaded object. */
	static char image[ContainerCapacity];
	fatbin_wrapper wrapper = { WrapperMagic, WrapperVersion, image, nullptr };
	symbol_value shadow = {}, result = second_input;
	void *address = &result;
	const int length = std::snprintf(image, sizeof(image), container_header,
	    sizeof(ptx) - 1, ptx);

	CHECK(length > 0 && static_cast<size_t>(length) < sizeof(image));
	void **module = __cudaRegisterFatBinary(&wrapper);
	CHECK(module != nullptr);
	if (module == nullptr)
		return (t_done(name));
	register_symbol(module, shadow, "counter", false);
	FAILS(cudaGetSymbolAddress(&address, shadow), expected);
	CHECK(address == &result);
	size_t bytes = SIZE_MAX;
	FAILS(cudaGetSymbolSize(&bytes, shadow), expected);
	CHECK_EQ(bytes, SIZE_MAX);
	FAILS(cudaMemcpyToSymbol(shadow, &first_input, sizeof(first_input)),
	    expected);
	FAILS(cudaMemcpyFromSymbol(&result, shadow, sizeof(result)), expected);
	CHECK_EQ(result.head, second_input.head);
	CHECK_EQ(result.tail, second_input.tail);
	__cudaUnregisterFatBinary(module);
	return (t_done(name));
}

} // namespace

int
main(int argc, char **argv)
{
	if (argc == 2 && std::strcmp(argv[1], "no-device") == 0)
		return (check_startup_failure(cudaErrorNoDevice,
		    "device symbols without a visible device"));
	if (argc == 2 && std::strcmp(argv[1], "driver-down") == 0)
		return (check_startup_failure(cudaErrorNotSupported,
		    "device symbols with an unavailable provider"));
	/* Static: the container reader accepts only memory of a loaded object. */
	static char image[ContainerCapacity];
	fatbin_wrapper wrapper = { WrapperMagic, WrapperVersion, image, nullptr };
	symbol_value first = {}, second = {}, table = {}, unknown = {}, result = {};
	void *address = &result;
	const int length = std::snprintf(image, sizeof(image), container_header,
	    sizeof(ptx) - 1, ptx);

	CHECK(length > 0 && static_cast<size_t>(length) < sizeof(image));
	if (length <= 0 || static_cast<size_t>(length) >= sizeof(image))
		return (t_done("Runtime symbol registration and copies"));
	void **module_a = __cudaRegisterFatBinary(&wrapper);
	void **module_b = __cudaRegisterFatBinary(&wrapper);
	CHECK(module_a != nullptr);
	CHECK(module_b != nullptr);
	if (module_a != nullptr && module_b != nullptr) {
		register_symbol(module_a, first, "counter", false);
		register_symbol(module_b, second, "counter", false);
		register_symbol(module_a, table, "table", true);
		register_symbol(module_b, unknown, "missing_global", false);
		__cudaRegisterFatBinaryEnd(module_a);
		__cudaRegisterFatBinaryEnd(module_b);
		size_t bytes = SIZE_MAX;
		CHECK_EQ(cudaGetSymbolSize(&bytes, first), cudaSuccess);
		CHECK_EQ(bytes, sizeof(symbol_value));
		CHECK_EQ(cudaGetSymbolSize(&bytes, table), cudaSuccess);
		CHECK_EQ(bytes, sizeof(symbol_value));
		check_transfers(first, second, table);
		check_refusals(first, unknown);

		/* The registrations survive reset and fetch a freshly loaded module. */
		CHECK_EQ(cudaDeviceReset(), cudaSuccess);
		CHECK_EQ(cudaMemcpyFromSymbol(&result, second, sizeof(result)),
		    cudaSuccess);
		CHECK_EQ(result.head, 0);
		CHECK_EQ(result.tail, 0);

		/* Unregister removes only that module's host shadows. */
		__cudaUnregisterFatBinary(module_a);
		module_a = nullptr;
		FAILS(cudaGetSymbolAddress(&address, first), cudaErrorInvalidSymbol);
		CHECK(address == &result);
		bytes = SIZE_MAX;
		FAILS(cudaGetSymbolSize(&bytes, first), cudaErrorInvalidSymbol);
		CHECK_EQ(bytes, SIZE_MAX);
		CHECK_EQ(cudaGetSymbolSize(&bytes, second), cudaSuccess);
		CHECK_EQ(bytes, sizeof(symbol_value));
		FAILS(cudaMemcpyFromSymbol(&result, table, sizeof(result)),
		    cudaErrorInvalidSymbol);
		CHECK_EQ(cudaMemcpyToSymbol(second, &second_input,
		    sizeof(second_input)), cudaSuccess);
	}
	if (module_a != nullptr)
		__cudaUnregisterFatBinary(module_a);
	if (module_b != nullptr)
		__cudaUnregisterFatBinary(module_b);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("Runtime symbol registration and copies"));
}
