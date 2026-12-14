# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# nvcc, the compiler driver of the cuda-native SDK.  mksdk.sh builds it into
# the tree as bin/nvcc: it copies these sources, fills in the version
# placeholders, and compiles them with the clang search of fatbin/cn_clang.c.
# This Makefile holds the list of the sources, so that the build and the
# tests agree on what nvcc is made of (lib/cuda-native/sources.sh reads it).

SRCS=	nvcc_main.c nvcc_options.c nvcc_parse.c nvcc_arch.c nvcc_clang.c \
	nvcc_phases.c nvcc_verbose.c nvcc_version.c nvcc_util.c nvcc_fixes.c

# nvcc_options.def, the option table, is a data file that nvcc_options.c
# includes; mksdk.sh copies it beside the sources.

all:
	@echo "the sources of nvcc are here; mksdk.sh builds them"
