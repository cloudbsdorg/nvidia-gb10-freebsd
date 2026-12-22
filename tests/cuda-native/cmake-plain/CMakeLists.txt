# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cmake-plain - the smallest CMake CUDA project (Track #2433): one language,
# one source, no flags.  tests/cuda_native_nvcc_test.sh builds it with
# CMAKE_CUDA_COMPILER=<sdk>/bin/clang++ to show that the SDK's clang++ needs
# nothing else for the offload link.
cmake_minimum_required(VERSION 3.20)
project(x CUDA)
add_executable(x x.cu)
