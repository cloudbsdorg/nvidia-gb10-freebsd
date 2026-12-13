# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# The container of a fat binary and the tools that read and write it.  The
# tools are built by mksdk.sh, which copies the sources into the tree of
# the SDK and compiles them there; this Makefile holds the list of the
# sources, so that the runtime, the SDK tree and the tests agree on what
# the tools are made of (lib/sources.sh reads it).

# The container of a fat binary: the reader and the writer, the part the
# runtime links with.
CONTAINER_SRCS=	cnfatbin.c cnfatbin_bound.c cnfatbin_reader.c \
		cnfatbin_writer.c cnfatbin_sha256.c
# The cuda-native cubin, version 2: its reader (with the framing of the
# answer inside it) and its writer.  ptxas writes it,
# cuda-objdump lists it, nvfatbin checks it and libcuda loads it (with the
# digest of the container reader).
CUBIN_SRCS=	cncubin.c cncubin_write.c
SRCS=	${CONTAINER_SRCS} ${CUBIN_SRCS} cntool.c nvfatbin.c nvfatbin_args.c \
		cuda-objdump.c cuda-objdump-elf.c cuda-objdump-cubin.c

# The search for the clang the SDK is built by and for, and the tool that
# prints it.
CLANG_SRCS=	cn_clang.c cuda-native-clang.c cntool.c

all:
	@echo "the sources of the fatbin tools are here; mksdk.sh builds them"
