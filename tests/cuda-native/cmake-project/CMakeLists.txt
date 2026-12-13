# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# A two-file CUDA project: the smallest build that makes CMake identify the
# CUDA compiler, test its ABI and build a host and a device source.  The
# test suite of nvcc configures it (tests/cuda_native_nvcc_test.sh).
cmake_minimum_required(VERSION 3.20)
project(cn_cmake_project LANGUAGES CXX CUDA)
set(CMAKE_CUDA_STANDARD 17)
add_executable(cn_cmake_project main.cpp kernel.cu)
