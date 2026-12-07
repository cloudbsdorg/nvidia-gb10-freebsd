/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-objdump-elf.c - the ELF side of cuda-objdump: finding the fatbin
 * section of an object file.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libelf.h>
#include <gelf.h>

#include "cntool.h"
#include "cuda-objdump-elf.h"

#define TOOL_NAME "cuda-objdump"

enum fatbin_section_result
read_fatbin_section(const char *path, uint8_t **data, size_t *size)
{
	Elf *elf;
	Elf_Scn *scn;
	size_t shstrndx = 0;
	int fd;
	enum fatbin_section_result found = FATBIN_SECTION_MISSING;

	/* libelf needs its version before any other call. */
	if (elf_version(EV_CURRENT) == EV_NONE)
		return FATBIN_SECTION_NOT_ELF;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return FATBIN_SECTION_NOT_ELF;
	elf = elf_begin(fd, ELF_C_READ, NULL);
	if (elf == NULL) {
		close(fd);
		return FATBIN_SECTION_NOT_ELF;
	}
	if (elf_kind(elf) != ELF_K_ELF) {
		elf_end(elf);
		close(fd);
		return FATBIN_SECTION_NOT_ELF;
	}
	if (elf_getshdrstrndx(elf, &shstrndx) != 0) {
		elf_end(elf);
		close(fd);
		return FATBIN_SECTION_NOT_ELF;
	}
	scn = elf_nextscn(elf, NULL);
	/* Time: O(sections in the file).  Space: O(container size). */
	while (scn != NULL) {
		size_t name_offset = 0;
		const char *name;

		/* The name of a section is an offset in the string table of
		 * the section headers, not the index of the section. */
		if (gelf_getclass(elf) == ELFCLASS64) {
			Elf64_Shdr *shdr = elf64_getshdr(scn);

			if (shdr != NULL)
				name_offset = shdr->sh_name;
		} else {
			Elf32_Shdr *shdr = elf32_getshdr(scn);

			if (shdr != NULL)
				name_offset = shdr->sh_name;
		}
		name = elf_strptr(elf, shstrndx, name_offset);
		if (name != NULL && strcmp(name, FATBIN_SECTION) == 0) {
			Elf_Data *section = elf_getdata(scn, NULL);

			if (section == NULL || section->d_buf == NULL ||
			    section->d_size == 0)
				break;
			*data = malloc(section->d_size);
			if (*data == NULL) {
				elf_end(elf);
				close(fd);
				cntool_fail(TOOL_NAME, 1, "host memory exhausted");
			}
			memcpy(*data, section->d_buf, section->d_size);
			*size = section->d_size;
			found = FATBIN_SECTION_FOUND;
			break;
		}
		scn = elf_nextscn(elf, scn);
	}
	elf_end(elf);
	close(fd);
	return found;
}
