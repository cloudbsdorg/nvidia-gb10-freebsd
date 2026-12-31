/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Native Lt algorithm tokens and their fixed capabilities and configuration.
 */
#include <limits.h>
#include <string.h>

#include "cublaslt_internal.h"
#include "cublaslt_narrow.h"

/* Existing heuristic token tags. */
#define CBLT_ALGO_FP8 UINT64_C(0x43424c5446503801)
#define CBLT_ALGO_FP4 UINT64_C(0x43424c5446503401)
#define CBLT_ALGO_F16 UINT64_C(0x43424c5446313601)
#define CBLT_ALGO_BF16 UINT64_C(0x43424c5442463601)

enum narrow_algo_word {
	CBLT_ALGO_KERNEL, CBLT_ALGO_OUTPUT, CBLT_ALGO_BINDING, CBLT_ALGO_SPLIT_K
};

enum {
	CBLT_ALGO_BOUND = 1,
	CBLT_SPLIT_K_DISABLED = 0,
	CBLT_SPLIT_K_UNSPLIT = 1
};

static const cublasLtMatmulAlgo_t legacy_algos[CBLT_INPUT_COUNT] = {
	[CBLT_INPUT_FP8] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_FP8 } },
	[CBLT_INPUT_FP4] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_FP4 } },
	[CBLT_INPUT_F16] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_F16 } },
	[CBLT_INPUT_BF16] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_BF16 } }
};

bool
cblt_narrow_output_supported(enum cblt_narrow_input input, int32_t output)
{
	if (cblt_input_is_wide(input))
		return (output == CUDA_R_32F || output == CUDA_R_16F || output == CUDA_R_16BF);
	return (output == CUDA_R_32F || output == CUDA_R_16BF ||
	    (input == CBLT_INPUT_FP4 && output == CUDA_R_16F));
}

cublasLtMatmulAlgo_t
cblt_narrow_algo_make(enum cblt_narrow_input input, int32_t output)
{
	cublasLtMatmulAlgo_t algo = legacy_algos[input];

	algo.data[CBLT_ALGO_OUTPUT] = (uint64_t)output;
	algo.data[CBLT_ALGO_BINDING] = CBLT_ALGO_BOUND;
	return (algo);
}

static enum cblt_narrow_input
narrow_algo_input(const cublasLtMatmulAlgo_t *algo)
{
	switch (algo->data[CBLT_ALGO_KERNEL]) {
	case CBLT_ALGO_FP8:
		return (CBLT_INPUT_FP8);
	case CBLT_ALGO_FP4:
		return (CBLT_INPUT_FP4);
	case CBLT_ALGO_F16:
		return (CBLT_INPUT_F16);
	case CBLT_ALGO_BF16:
		return (CBLT_INPUT_BF16);
	default:
		return (CBLT_INPUT_COUNT);
	}
}

bool
cblt_narrow_algo_read(const cublasLtMatmulAlgo_t *algo,
    struct cblt_narrow_algo_info *info)
{
	struct cblt_narrow_algo_info parsed;
	cublasLtMatmulAlgo_t expected;

	if (algo == NULL || algo->data[CBLT_ALGO_OUTPUT] > INT32_MAX ||
	    algo->data[CBLT_ALGO_SPLIT_K] > CBLT_SPLIT_K_UNSPLIT)
		return (false);
	parsed = (struct cblt_narrow_algo_info){
	    .input = narrow_algo_input(algo),
	    .output = (int32_t)algo->data[CBLT_ALGO_OUTPUT],
	    .split_k = (uint32_t)algo->data[CBLT_ALGO_SPLIT_K],
	    .bound = algo->data[CBLT_ALGO_BINDING] == CBLT_ALGO_BOUND
	};
	if (parsed.input == CBLT_INPUT_COUNT ||
	    !cblt_narrow_output_supported(parsed.input, parsed.output))
		return (false);
	/* Legacy tokens contain only the tag. Their zero output word is FP32. */
	expected = parsed.bound ? cblt_narrow_algo_make(parsed.input,
	    parsed.output) : legacy_algos[parsed.input];
	expected.data[CBLT_ALGO_SPLIT_K] = parsed.split_k;
	if (memcmp(algo, &expected, sizeof(expected)) != 0)
		return (false);
	*info = parsed;
	return (true);
}

struct algo_attribute {
	uint64_t value;
	size_t width;
};

#define ATTR(value_type, initial) { .value = initial, .width = sizeof(value_type) }

enum {
	CBLT_CAPABILITY_ABSENT = 0, CBLT_CAPABILITY_PRESENT = 1,
	CBLT_CONFIG_SWIZZLE_DISABLED = 0, CBLT_CONFIG_BASE_OPTION = 0,
	CBLT_CAP_COUNT = CUBLASLT_ALGO_CAP_POINTER_ARRAY_GROUPED_SUPPORT + 1,
	CBLT_CONFIG_COUNT = CUBLASLT_ALGO_CONFIG_CLUSTER_SHAPE_ID + 1
};

static const struct algo_attribute capabilities[CBLT_CAP_COUNT] = {
	[CUBLASLT_ALGO_CAP_SPLITK_SUPPORT] = ATTR(int32_t, CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_REDUCTION_SCHEME_MASK] = ATTR(uint32_t,
	    CUBLASLT_REDUCTION_SCHEME_NONE),
	[CUBLASLT_ALGO_CAP_CTA_SWIZZLING_SUPPORT] = ATTR(uint32_t,
	    CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_STRIDED_BATCH_SUPPORT] = ATTR(int32_t,
	    CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_OUT_OF_PLACE_RESULT_SUPPORT] = ATTR(int32_t,
	    CBLT_CAPABILITY_PRESENT),
	[CUBLASLT_ALGO_CAP_UPLO_SUPPORT] = ATTR(int32_t, CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_TILE_IDS] = ATTR(uint32_t, CUBLASLT_MATMUL_TILE_UNDEFINED),
	[CUBLASLT_ALGO_CAP_CUSTOM_OPTION_MAX] = ATTR(int32_t, CBLT_CONFIG_BASE_OPTION),
	[CUBLASLT_ALGO_CAP_MATHMODE_IMPL] = ATTR(int32_t, CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_GAUSSIAN_IMPL] = ATTR(int32_t, CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_CUSTOM_MEMORY_ORDER] = ATTR(int32_t, CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_POINTER_MODE_MASK] = ATTR(uint32_t,
	    CUBLASLT_POINTER_MODE_MASK_HOST),
	[CUBLASLT_ALGO_CAP_EPILOGUE_MASK] = ATTR(uint32_t, CUBLASLT_EPILOGUE_DEFAULT),
	[CUBLASLT_ALGO_CAP_STAGES_IDS] = ATTR(uint32_t, CUBLASLT_MATMUL_STAGES_UNDEFINED),
	[CUBLASLT_ALGO_CAP_LD_NEGATIVE] = ATTR(uint32_t, CBLT_CAPABILITY_ABSENT),
	/* Packed operands are decoded into float before the inner product. */
	[CUBLASLT_ALGO_CAP_NUMERICAL_IMPL_FLAGS] = ATTR(uint64_t,
	    CUBLASLT_NUMERICAL_IMPL_FLAGS_FMA |
	    CUBLASLT_NUMERICAL_IMPL_FLAGS_ACCUMULATOR_32F |
	    CUBLASLT_NUMERICAL_IMPL_FLAGS_INPUT_32F),
	[CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_A_BYTES] = { .width = sizeof(uint32_t) },
	[CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_B_BYTES] = { .width = sizeof(uint32_t) },
	[CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_C_BYTES] = { .width = sizeof(uint32_t) },
	[CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_D_BYTES] = { .width = sizeof(uint32_t) },
	[CUBLASLT_ALGO_CAP_POINTER_ARRAY_BATCH_SUPPORT] = ATTR(int32_t,
	    CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_FLOATING_POINT_EMULATION_SUPPORT] = ATTR(int32_t,
	    CBLT_CAPABILITY_ABSENT),
	[CUBLASLT_ALGO_CAP_POINTER_ARRAY_GROUPED_SUPPORT] = ATTR(int32_t,
	    CBLT_CAPABILITY_ABSENT)
};

static const struct algo_attribute configs[CBLT_CONFIG_COUNT] = {
	[CUBLASLT_ALGO_CONFIG_ID] = { .width = sizeof(int32_t) },
	[CUBLASLT_ALGO_CONFIG_TILE_ID] = ATTR(uint32_t, CUBLASLT_MATMUL_TILE_UNDEFINED),
	[CUBLASLT_ALGO_CONFIG_SPLITK_NUM] = ATTR(uint32_t, CBLT_SPLIT_K_DISABLED),
	[CUBLASLT_ALGO_CONFIG_REDUCTION_SCHEME] = ATTR(uint32_t,
	    CUBLASLT_REDUCTION_SCHEME_NONE),
	[CUBLASLT_ALGO_CONFIG_CTA_SWIZZLING] = ATTR(uint32_t, CBLT_CONFIG_SWIZZLE_DISABLED),
	[CUBLASLT_ALGO_CONFIG_CUSTOM_OPTION] = ATTR(uint32_t, CBLT_CONFIG_BASE_OPTION),
	[CUBLASLT_ALGO_CONFIG_STAGES_ID] = ATTR(uint32_t,
	    CUBLASLT_MATMUL_STAGES_UNDEFINED),
	[CUBLASLT_ALGO_CONFIG_INNER_SHAPE_ID] = ATTR(uint16_t,
	    CUBLASLT_MATMUL_INNER_SHAPE_UNDEFINED),
	[CUBLASLT_ALGO_CONFIG_CLUSTER_SHAPE_ID] = ATTR(uint16_t, CUBLASLT_CLUSTER_SHAPE_AUTO)
};

static cublasStatus_t
read_attribute(struct algo_attribute value, void *buf, size_t bytes,
    size_t *written)
{
	const uint16_t value16 = (uint16_t)value.value;
	const uint32_t value32 = (uint32_t)value.value;

	switch (value.width) {
	case sizeof(value16):
		return (cblt_attr_load(&value16, value.width, buf, bytes, written));
	case sizeof(value32):
		return (cblt_attr_load(&value32, value.width, buf, bytes, written));
	case sizeof(value.value):
		return (cblt_attr_load(&value.value, value.width, buf, bytes, written));
	default:
		return (CUBLAS_STATUS_INVALID_VALUE);
	}
}

static uint32_t
algo_alignment(const struct cblt_narrow_algo_info *info, bool input)
{
	if (info->input == CBLT_INPUT_FP4)
		return (CBLT_FP4_ALIGNMENT);
	if (input)
		return (cblt_input_is_wide(info->input) ? _Alignof(uint16_t) : _Alignof(uint8_t));
	if (info->output == CUDA_R_32F)
		return (_Alignof(float));
	return (_Alignof(uint16_t));
}

cublasStatus_t
cublasLtMatmulAlgoCapGetAttribute(const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulAlgoCapAttributes_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	const int index = (int)attr;
	struct cblt_narrow_algo_info info;
	struct algo_attribute value;

	if (index < 0 || index >= CBLT_CAP_COUNT ||
	    !cblt_narrow_algo_read(algo, &info))
		return (CUBLAS_STATUS_INVALID_VALUE);
	value = capabilities[index];
	switch (attr) {
	case CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_A_BYTES:
	case CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_B_BYTES:
		value.value = algo_alignment(&info, true);
		break;
	case CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_C_BYTES:
	case CUBLASLT_ALGO_CAP_MIN_ALIGNMENT_D_BYTES:
		value.value = algo_alignment(&info, false);
		break;
	case CUBLASLT_ALGO_CAP_TILE_IDS:
	case CUBLASLT_ALGO_CAP_STAGES_IDS:
		/* These IDs are arrays; the caller may provide extra capacity. */
		if (sizeInBytes > value.width)
			sizeInBytes = value.width;
		break;
	default:
		break;
	}
	return (read_attribute(value, buf, sizeInBytes, sizeWritten));
}

cublasStatus_t
cublasLtMatmulAlgoConfigGetAttribute(const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulAlgoConfigAttributes_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	const int index = (int)attr;
	struct cblt_narrow_algo_info info;
	struct algo_attribute value;

	if (index < 0 || index >= CBLT_CONFIG_COUNT ||
	    !cblt_narrow_algo_read(algo, &info))
		return (CUBLAS_STATUS_INVALID_VALUE);
	value = configs[index];
	if (attr == CUBLASLT_ALGO_CONFIG_ID)
		value.value = info.input;
	else if (attr == CUBLASLT_ALGO_CONFIG_SPLITK_NUM)
		value.value = info.split_k;
	return (read_attribute(value, buf, sizeInBytes, sizeWritten));
}

static uint32_t
config_input(const void *buf, size_t size)
{
	uint32_t value;
	uint16_t short_value;

	if (size == sizeof(short_value)) {
		memcpy(&short_value, buf, sizeof(short_value));
		return (short_value);
	}
	memcpy(&value, buf, sizeof(value));
	return (value);
}

cublasStatus_t
cublasLtMatmulAlgoConfigSetAttribute(cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulAlgoConfigAttributes_t attr, const void *buf, size_t sizeInBytes)
{
	const int index = (int)attr;
	struct cblt_narrow_algo_info info;
	uint32_t value;

	if (index < 0 || index >= CBLT_CONFIG_COUNT ||
	    attr == CUBLASLT_ALGO_CONFIG_ID || buf == NULL ||
	    sizeInBytes != configs[index].width || !cblt_narrow_algo_read(algo, &info))
		return (CUBLAS_STATUS_INVALID_VALUE);
	value = config_input(buf, sizeInBytes);
	if (attr != CUBLASLT_ALGO_CONFIG_SPLITK_NUM)
		return (value == configs[index].value ? CUBLAS_STATUS_SUCCESS :
		    CUBLAS_STATUS_NOT_SUPPORTED);
	/* Zero and one both leave the kernel's K loop whole. */
	if (value > CBLT_SPLIT_K_UNSPLIT)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	algo->data[CBLT_ALGO_SPLIT_K] = value;
	return (CUBLAS_STATUS_SUCCESS);
}
