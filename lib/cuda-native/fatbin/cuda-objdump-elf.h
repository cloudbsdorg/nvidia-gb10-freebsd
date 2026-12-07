/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-objdump-elf.h - the ELF side of cuda-objdump: finding the fatbin
 * section of an object file.
 */
#ifndef CUDA_OBJDUMP_ELF_H
#define CUDA_OBJDUMP_ELF_H

#include <stddef.h>
#include <stdint.h>

/* The name of the tool: the one the messages and the schema carry. */
#define TOOL_NAME "cuda-objdump"

/* The section clang puts the container in. */
#define FATBIN_SECTION ".nv_fatbin"

/* What the search for the fatbin section found. */
enum fatbin_section_result {
	FATBIN_SECTION_FOUND = 0,	/* the section was copied out */
	FATBIN_SECTION_NOT_ELF,		/* the file is not an ELF at all */
	FATBIN_SECTION_MISSING		/* an ELF without the section */
};

/*
 * Find the .nv_fatbin section of an ELF file and copy it out (the caller
 * frees it).
 */
enum fatbin_section_result read_fatbin_section(const char *path,
    uint8_t **data, size_t *size);

#endif /* CUDA_OBJDUMP_ELF_H */
