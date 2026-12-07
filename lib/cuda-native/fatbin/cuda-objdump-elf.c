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

int
read_fatbin_section(const char *path, uint8_t **data, size_t *size)
{
	Elf *elf;
	Elf_Scn *scn;
	size_t shstrndx = 0;
	int fd;
	int found = 2;

	/* libelf needs its version before any other call. */
	if (elf_version(EV_CURRENT) == EV_NONE)
		return 1;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 1;
	elf = elf_begin(fd, ELF_C_READ, NULL);
	if (elf == NULL) {
		close(fd);
		return 1;
	}
	if (elf_kind(elf) != ELF_K_ELF) {
		elf_end(elf);
		close(fd);
		return 1;
	}
	if (elf_getshdrstrndx(elf, &shstrndx) != 0) {
		elf_end(elf);
		close(fd);
		return 1;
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
			found = 0;
			break;
		}
		scn = elf_nextscn(elf, scn);
	}
	elf_end(elf);
	close(fd);
	return found;
}
