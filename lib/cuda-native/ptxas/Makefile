# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# ptxas, the PTX assembler of the cuda-native SDK.  mksdk.sh builds it into
# the tree as bin/nvptxas (bin/ptxas is the same program): it copies these
# sources, fills in the version placeholders, and compiles them with the
# cubin writer of ../fatbin.  This Makefile holds the list of the sources, so
# that the build and the tests agree on what ptxas is made of
# (lib/cuda-native/sources.sh reads it).

SRCS=	ptxas_main.c ptxas_options.c ptxas_input.c ptxas_helper.c \
	ptxas_run.c ptxas_report.c ptx_lower.c ptx_lower_source.c ptx_lower_select.c ptx_lower_bytes.c ptx_lower_fields.c ptx_lower_video.c ptx_lower_half.c ptx_lower_convert.c ptx_lower_warp.c ptx_lower_mma.c ptx_lower_mma_parse.c

# ptxas_options.def, the option table, is a data file that ptxas_options.c
# includes; mksdk.sh copies it beside the sources.

all:
	@echo "the sources of ptxas are here; mksdk.sh builds them"
