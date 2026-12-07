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

/* The section clang puts the container in. */
#define FATBIN_SECTION ".nv_fatbin"

/*
 * Find the .nv_fatbin section of an ELF file and copy it out (the caller
 * frees it).  Returns 0 when the section was found, 1 when the file is not
 * an ELF at all and 2 when it is an ELF without the section.
 */
int read_fatbin_section(const char *path, uint8_t **data, size_t *size);

#endif /* CUDA_OBJDUMP_ELF_H */
