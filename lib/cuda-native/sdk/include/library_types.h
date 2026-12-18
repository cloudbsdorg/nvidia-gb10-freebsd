/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <library_types.h> - cuda-native libcublas (Track #2432).  The data types
 * the CUDA libraries name their matrices with.  The values are the ones the
 * public CUDA library documentation lists.
 */
#ifndef LIBRARY_TYPES_H_
#define LIBRARY_TYPES_H_

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libraryPropertyType_t {
	MAJOR_VERSION = 0,
	MINOR_VERSION = 1,
	PATCH_LEVEL = 2
} libraryPropertyType;

typedef enum cudaDataType_t {
	CUDA_R_32F = 0,
	CUDA_R_64F = 1,
	CUDA_R_16F = 2,
	CUDA_R_8I = 3,
	CUDA_C_32F = 4,
	CUDA_C_64F = 5,
	CUDA_C_16F = 6,
	CUDA_C_8I = 7,
	CUDA_R_8U = 8,
	CUDA_C_8U = 9,
	CUDA_R_32I = 10,
	CUDA_C_32I = 11,
	CUDA_R_32U = 12,
	CUDA_C_32U = 13,
	CUDA_R_16BF = 14,
	CUDA_C_16BF = 15,
	CUDA_R_4I = 16,
	CUDA_C_4I = 17,
	CUDA_R_4U = 18,
	CUDA_C_4U = 19,
	CUDA_R_16I = 20,
	CUDA_C_16I = 21,
	CUDA_R_16U = 22,
	CUDA_C_16U = 23,
	CUDA_R_64I = 24,
	CUDA_C_64I = 25,
	CUDA_R_64U = 26,
	CUDA_C_64U = 27,
	CUDA_R_8F_E4M3 = 28,
	CUDA_R_8F_E5M2 = 29,
	CUDA_R_8F_UE8M0 = 30,
	CUDA_R_6F_E2M3 = 31,
	CUDA_R_6F_E3M2 = 32,
	CUDA_R_4F_E2M1 = 33
} cudaDataType;
/* The tag name is a type of its own in C, as it is in C++. */
typedef enum cudaDataType_t cudaDataType_t;

#ifdef __cplusplus
}
#endif

#endif /* LIBRARY_TYPES_H_ */
