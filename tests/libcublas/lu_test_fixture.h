/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_LU_TEST_FIXTURE_H
#define CUBLAS_LU_TEST_FIXTURE_H

#include "solver_numeric_fixture.h"

constexpr int permutation_order = 3;
constexpr int permutation_ld = permutation_order + 1;
// C indexes the array from zero. Each stored pivot row is one-based.
constexpr int first_pivot_row = 1;
constexpr int second_pivot_row = first_pivot_row + 1;
constexpr int third_pivot_row = second_pivot_row + 1;
// Successive row swaps (first, second), then (second, third).
constexpr std::array<int, permutation_order> cyclic_pivots = {
    second_pivot_row, third_pivot_row, third_pivot_row
};

// These finite powers of two overflow or underflow if squared in binary64.
constexpr double tiny_complex_divisor = 0x1p-900;
constexpr double large_complex_divisor = 0x1p900;

#if defined(TEST_FLOAT)
constexpr auto factorize = cublasSgetrfBatched;
#elif defined(TEST_DOUBLE)
constexpr auto factorize = cublasDgetrfBatched;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto factorize = cublasZgetrfBatched;
#else
constexpr auto factorize = cublasCgetrfBatched;
#endif

enum FactorizationInfo {
	factorization_success = 0,
	singular_first_diagonal = 1,
	singular_second_diagonal = 2,
	invalid_order_argument = -2,
	invalid_matrix_argument = -3,
	invalid_leading_argument = -4,
	untouched = -99
};

#endif
