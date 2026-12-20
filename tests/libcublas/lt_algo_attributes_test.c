/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <limits.h>
#include <string.h>

#include "lt_attribute_fixture.h"
#include "lt_matmul_fixture.h"

enum {
	CAPABILITY_ABSENT = 0, CAPABILITY_PRESENT = 1,
	UNSPLIT_K = 1, SPLIT_K = 2,
	RESERVED_ATTRIBUTE = INT_MAX, NEGATIVE_ATTRIBUTE = -1,
	FP4_OPERAND_ALIGNMENT = 16,
	FP8_VALUE_ONE = 0x38, FP8_VALUE_TWO = 0x40, EXPECTED_PRODUCT = 2
};

static cublasStatus_t
read_capability(const void *algo, int attr, void *buf,
    size_t bytes, size_t *written)
{
	return (cublasLtMatmulAlgoCapGetAttribute(algo, attr, buf, bytes, written));
}

static cublasStatus_t
read_configuration(const void *algo, int attr, void *buf,
    size_t bytes, size_t *written)
{
	return (cublasLtMatmulAlgoConfigGetAttribute(algo, attr, buf, bytes,
	    written));
}

static void
check_invalid_reads(lt_attribute_reader read, const cublasLtMatmulAlgo_t *algo, int attr)
{
	const cublasLtMatmulAlgo_t invalid = { 0 };
	const uint64_t pristine = UINT64_MAX;
	uint64_t result = pristine;
	size_t written = SIZE_MAX;
	const size_t width = sizeof(uint32_t);

	CHECK(read(NULL, attr, &result, width, &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(&invalid, attr, &result, width, &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, NEGATIVE_ATTRIBUTE, &result, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, RESERVED_ATTRIBUTE, &result, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, attr, NULL, 0, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, attr, NULL, width, &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, attr, &result, width - 1, &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(algo, attr, &result, width + 1, &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(written == SIZE_MAX && result == pristine);
}

static void
check_list(const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulAlgoCapAttributes_t attr, uint32_t expected)
{
	enum { BUFFER_ENTRIES = 3 };
	uint32_t list[BUFFER_ENTRIES] = { UINT32_MAX, UINT32_MAX, UINT32_MAX };
	size_t written = SIZE_MAX;

	check_lt_attribute_value(read_capability, algo, attr, &expected, sizeof(expected));
	CHECK(cublasLtMatmulAlgoCapGetAttribute(algo, attr, list,
	    sizeof(list), &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(list[0]));
	CHECK(list[0] == expected);
	for (size_t i = 1; i < BUFFER_ENTRIES; i++)
		CHECK(list[i] == UINT32_MAX);
}

struct cap_u32 {
	cublasLtMatmulAlgoCapAttributes_t attr;
	uint32_t value;
};

static void
check_capabilities(const cublasLtMatmulAlgo_t *algo, uint32_t input_align,
    uint32_t output_align)
{
	const uint64_t numeric = CUBLASLT_NUMERICAL_IMPL_FLAGS_FMA |
	    CUBLASLT_NUMERICAL_IMPL_FLAGS_ACCUMULATOR_32F |
	    CUBLASLT_NUMERICAL_IMPL_FLAGS_INPUT_32F;
	const uint32_t unsupported = CAPABILITY_ABSENT;
	const cublasLtMatmulAlgoCapAttributes_t absent[] = {
		CUBLASLT_ALGO_CAP_SPLITK_SUPPORT,
		CUBLASLT_ALGO_CAP_CTA_SWIZZLING_SUPPORT,
		CUBLASLT_ALGO_CAP_STRIDED_BATCH_SUPPORT,
		CUBLASLT_ALGO_CAP_POINTER_ARRAY_BATCH_SUPPORT,
		CUBLASLT_ALGO_CAP_POINTER_ARRAY_GROUPED_SUPPORT,
		CUBLASLT_ALGO_CAP_FLOATING_POINT_EMULATION_SUPPORT,
		CUBLASLT_ALGO_CAP_UPLO_SUPPORT,
		CUBLASLT_ALGO_CAP_CUSTOM_OPTION_MAX,
		CUBLASLT_ALGO_CAP_MATHMODE_IMPL,
		CUBLASLT_ALGO_CAP_GAUSSIAN_IMPL,
		CUBLASLT_ALGO_CAP_CUSTOM_MEMORY_ORDER,
		CUBLASLT_ALGO_CAP_LD_NEGATIVE,
	};
	const struct cap_u32 caps[] = {
		{ .attr = CUBLASLT_ALGO_CAP_REDUCTION_SCHEME_MASK,
		  .value = CUBLASLT_REDUCTION_SCHEME_NONE },
		{ .attr = CUBLASLT_ALGO_CAP_OUT_OF_PLACE_RESULT_SUPPORT, .value = CAPABILITY_PRESENT },
		{ .attr = CUBLASLT_ALGO_CAP_POINTER_MODE_MASK, .value = CUBLASLT_POINTER_MODE_MASK_HOST },
		{ .attr = CUBLASLT_ALGO_CAP_EPILOGUE_MASK, .value = CUBLASLT_EPILOGUE_DEFAULT },
		{ .attr = CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_A_BYTES, .value = input_align },
		{ .attr = CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_B_BYTES, .value = input_align },
		{ .attr = CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_C_BYTES, .value = output_align },
		{ .attr = CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_D_BYTES, .value = output_align }
	};

	for (size_t i = 0; i < sizeof(absent) / sizeof(absent[0]); i++)
		check_lt_attribute_value(read_capability, algo, absent[i],
		    &unsupported, sizeof(unsupported));
	for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++)
		check_lt_attribute_value(read_capability, algo, caps[i].attr, &caps[i].value,
		    sizeof(caps[i].value));
	check_lt_attribute_value(read_capability, algo, CUBLASLT_ALGO_CAP_NUMERICAL_IMPL_FLAGS,
	    &numeric, sizeof(numeric));
	check_list(algo, CUBLASLT_ALGO_CAP_TILE_IDS, CUBLASLT_MATMUL_TILE_UNDEFINED);
	check_list(algo, CUBLASLT_ALGO_CAP_STAGES_IDS, CUBLASLT_MATMUL_STAGES_UNDEFINED);
	check_invalid_reads(read_capability, algo, CUBLASLT_ALGO_CAP_SPLITK_SUPPORT);
}

struct config_case {
	cublasLtMatmulAlgoConfigAttributes_t attr;
	const void *value;
	size_t width;
};

#define CONFIG_CASE(attribute, type, initial) { \
	.attr = attribute, .value = &(type){ initial }, .width = sizeof(type) \
}

static void
check_configs(cublasLtMatmulAlgo_t *algo, int32_t id)
{
	const struct config_case configs[] = {
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_TILE_ID, uint32_t, CUBLASLT_MATMUL_TILE_UNDEFINED),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_SPLITK_NUM, uint32_t, 0),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_REDUCTION_SCHEME, uint32_t, CUBLASLT_REDUCTION_SCHEME_NONE),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_CTA_SWIZZLING, uint32_t, 0),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_CUSTOM_OPTION, uint32_t, 0),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_STAGES_ID, uint32_t, CUBLASLT_MATMUL_STAGES_UNDEFINED),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_INNER_SHAPE_ID, uint16_t, CUBLASLT_MATMUL_INNER_SHAPE_UNDEFINED),
		CONFIG_CASE(CUBLASLT_ALGO_CONFIG_CLUSTER_SHAPE_ID, uint16_t, CUBLASLT_CLUSTER_SHAPE_AUTO)
	};
	const uint32_t unsplit = UNSPLIT_K;

	check_lt_attribute_value(read_configuration, algo, CUBLASLT_ALGO_CONFIG_ID, &id,
	    sizeof(id));
	for (size_t i = 0; i < sizeof(configs) / sizeof(configs[0]); i++) {
		const struct config_case *config = &configs[i];

		check_lt_attribute_value(read_configuration, algo, config->attr, config->value,
		    config->width);
		CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, config->attr,
		    config->value, config->width) == CUBLAS_STATUS_SUCCESS);
	}
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, CUBLASLT_ALGO_CONFIG_SPLITK_NUM,
	    &unsplit, sizeof(unsplit)) == CUBLAS_STATUS_SUCCESS);
	check_lt_attribute_value(read_configuration, algo, CUBLASLT_ALGO_CONFIG_SPLITK_NUM,
	    &unsplit, sizeof(unsplit));
	check_invalid_reads(read_configuration, algo, CUBLASLT_ALGO_CONFIG_SPLITK_NUM);
}

static void
check_invalid_writes(cublasLtMatmulAlgo_t *algo, int id)
{
	cublasLtMatmulAlgo_t empty = { 0 }, original = *algo;
	const uint32_t unsupported = SPLIT_K, unsplit = UNSPLIT_K;
	const uint16_t unsupported_shape = CAPABILITY_PRESENT;
	const cublasLtMatmulAlgoConfigAttributes_t attr = CUBLASLT_ALGO_CONFIG_SPLITK_NUM;

	CHECK(cublasLtMatmulAlgoConfigSetAttribute(NULL, attr, &unsplit,
	    sizeof(unsplit)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(&empty, attr, &unsplit,
	    sizeof(unsplit)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, RESERVED_ATTRIBUTE,
	    &unsplit, sizeof(unsplit)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, attr, NULL,
	    sizeof(unsplit)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, attr, &unsplit, 0) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, attr, &unsplit,
	    sizeof(unsupported_shape)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, CUBLASLT_ALGO_CONFIG_ID,
	    &id, sizeof(id)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, attr, &unsupported,
	    sizeof(unsupported)) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatmulAlgoConfigSetAttribute(algo, CUBLASLT_ALGO_CONFIG_INNER_SHAPE_ID,
	    &unsupported_shape, sizeof(unsupported_shape)) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(memcmp(algo, &original, sizeof(original)) == 0);
}

static cublasLtMatmulAlgo_t
check_tuple(cublasLtHandle_t handle, cudaDataType_t input, cudaDataType_t output,
    uint32_t input_align, uint32_t output_align)
{
	cublasLtMatmulAlgo_t algo;
	int id, count;

	CHECK(cublasLtMatmulAlgoGetIds(handle, CUBLAS_COMPUTE_32F, CUDA_R_32F,
	    input, input, output, output, 1, &id, &count) == CUBLAS_STATUS_SUCCESS);
	CHECK(count == 1);
	CHECK(cublasLtMatmulAlgoInit(handle, CUBLAS_COMPUTE_32F, CUDA_R_32F,
	    input, input, output, output, id, &algo) == CUBLAS_STATUS_SUCCESS);
	check_capabilities(&algo, input_align, output_align);
	check_configs(&algo, id);
	check_invalid_writes(&algo, id);
	return (algo);
}

int
main(void)
{
	const uint8_t a = FP8_VALUE_ONE, b = FP8_VALUE_TWO;
	const float alpha = 1.0f, beta = 0.0f;
	float c = 0.0f, d = 0.0f;
	struct lt_fixture f = { .a = &a, .b = &b };
	struct lt_call call = { .alpha = &alpha, .beta = &beta, .c = &c, .d = &d };
	cublasLtMatmulHeuristicResult_t result;
	cublasLtMatmulAlgo_t algo;

	fp8_fixture_init(&f, 1, NULL, NULL, NULL);
	CHECK(cublasLtMatrixLayoutCreate(&call.cd, CUDA_R_32F, 1, 1, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	call.dd = call.cd;
	(void)check_tuple(f.handle, CUDA_R_4F_E2M1, CUDA_R_16F,
	    FP4_OPERAND_ALIGNMENT, FP4_OPERAND_ALIGNMENT);
	(void)check_tuple(f.handle, CUDA_R_8F_E4M3, CUDA_R_16BF,
	    _Alignof(uint8_t), _Alignof(uint16_t));
	algo = check_tuple(f.handle, CUDA_R_8F_E4M3, CUDA_R_32F,
	    _Alignof(uint8_t), _Alignof(float));
	CHECK(cublasLtMatmulAlgoCheck(f.handle, f.desc, f.ad, f.bd, call.cd,
	    call.dd, &algo, &result) == CUBLAS_STATUS_SUCCESS);
	call.algo = &algo;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_SUCCESS);
	CHECK(d == EXPECTED_PRODUCT);
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
	lt_fixture_destroy(&f);
	return (EXIT_SUCCESS);
}
