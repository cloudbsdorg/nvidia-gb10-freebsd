/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_writer.c - the writer of the cuda-native fatbin container.  It
 * lays the container out the way LLVM's own writer does, so llvm-objdump
 * --offloading reads what we write, and it refuses to write a container the
 * reader or the runtime would refuse.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"
#include "cnfatbin_wire.h"

static const char *const member_keys[CNFATBIN_STRINGS_PER_ENTRY] = {
	CNFATBIN_KEY_TRIPLE,
	CNFATBIN_KEY_ARCH,
	CNFATBIN_KEY_FORMAT,
	CNFATBIN_KEY_SHA256
};

/* What the writer needs to know about one member. */
struct write_member {
	uint16_t image_kind;
	uint64_t string_table_offset;
	uint64_t key_offset[CNFATBIN_STRINGS_PER_ENTRY];
	uint64_t value_offset[CNFATBIN_STRINGS_PER_ENTRY];
	uint64_t value_size[CNFATBIN_STRINGS_PER_ENTRY];
	uint64_t image_offset;
	char arch[CNFATBIN_ARCH_MAX];
	char format[CNFATBIN_FORMAT_MAX];
	char sha256[CNFATBIN_SHA256_HEX_MAX + 1];
};

/*
 * The four values of one member, in the order of the string table.
 */
static void
member_values(const struct write_member *member,
    const char *values[CNFATBIN_STRINGS_PER_ENTRY])
{
	values[0] = CNFATBIN_TRIPLE;
	values[1] = member->arch;
	values[2] = member->format;
	values[3] = member->sha256;
}

/*
 * Fill in the member table: the image kind, the arch, the format and the
 * SHA-256 of the image.
 */
static enum cnfatbin_error
prepare_members(const struct cnfatbin_input *inputs, size_t count,
    struct write_member *members)
{
	size_t i;

	/* Time: O(members).  Space: O(members). */
	for (i = 0; i < count; i++) {
		struct write_member *member = &members[i];

		switch (inputs[i].kind) {
		case CNFATBIN_KIND_PTX:
			member->image_kind = CNFATBIN_IMG_PTX;
			snprintf(member->format, sizeof(member->format), "%s",
			    CNFATBIN_FORMAT_PTX);
			break;
		case CNFATBIN_KIND_CUBIN:
			member->image_kind = CNFATBIN_IMG_CUBIN;
			snprintf(member->format, sizeof(member->format), "%s",
			    CNFATBIN_FORMAT_CUBIN);
			break;
		default:
			return CNFATBIN_E_BAD_IMAGE_KIND;
		}
		if (inputs[i].suffix == 'a' || inputs[i].suffix == 'f')
			snprintf(member->arch, sizeof(member->arch), "sm_%u%c",
			    inputs[i].sm, inputs[i].suffix);
		else
			snprintf(member->arch, sizeof(member->arch), "sm_%u",
			    inputs[i].sm);
		cnfatbin_sha256_hex(inputs[i].data, inputs[i].size,
		    member->sha256);
	}
	return CNFATBIN_OK;
}

/*
 * The sizing pass: lay the container out and remember where every part
 * of it goes.  Nothing is written yet.
 */
static void
size_container(const struct cnfatbin_input *inputs, size_t count,
    struct write_member *members, uint64_t *total)
{
	const char *values[CNFATBIN_STRINGS_PER_ENTRY];
	uint64_t cursor = CNFATBIN_HEADER_SIZE;
	size_t i, j;

	cursor += (uint64_t)count * CNFATBIN_ENTRY_SIZE;
	/* The string tables of every entry, one after the other. */
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < count; i++) {
		members[i].string_table_offset = cursor;
		cursor += (uint64_t)CNFATBIN_STRINGS_PER_ENTRY *
		    CNFATBIN_STRING_ENTRY_SIZE;
	}
	/* The strings themselves: every key and value, NUL terminated. */
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < count; i++) {
		member_values(&members[i], values);
		for (j = 0; j < CNFATBIN_STRINGS_PER_ENTRY; j++) {
			members[i].key_offset[j] = cursor;
			cursor += (uint64_t)strlen(member_keys[j]) + 1;
		}
		for (j = 0; j < CNFATBIN_STRINGS_PER_ENTRY; j++) {
			members[i].value_offset[j] = cursor;
			members[i].value_size[j] = (uint64_t)strlen(values[j]);
			cursor += (uint64_t)strlen(values[j]) + 1;
		}
	}
	/* The images, each one 8-byte aligned. */
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < count; i++) {
		cursor = align_up(cursor, CNFATBIN_ALIGNMENT);
		members[i].image_offset = cursor;
		cursor += inputs[i].size;
	}
	*total = align_up(cursor, CNFATBIN_ALIGNMENT);
}

/*
 * The writing pass: put every part of the container where the sizing pass
 * said it goes.
 */
static void
write_container(const struct cnfatbin_input *inputs, size_t count,
    const struct write_member *members, uint8_t *out, uint64_t total)
{
	const char *values[CNFATBIN_STRINGS_PER_ENTRY];
	size_t i, j;

	out[0] = CNFATBIN_MAGIC_0;
	out[1] = CNFATBIN_MAGIC_1;
	out[2] = CNFATBIN_MAGIC_2;
	out[3] = CNFATBIN_MAGIC_3;
	write_le32(out + 4, CNFATBIN_VERSION);
	write_le64(out + 8, total);
	write_le64(out + 16, CNFATBIN_HEADER_SIZE);
	write_le64(out + 24, (uint64_t)count);

	/* The entries, one per member. */
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < count; i++) {
		uint8_t *entry = out + CNFATBIN_HEADER_SIZE +
		    i * CNFATBIN_ENTRY_SIZE;

		write_le16(entry, members[i].image_kind);
		write_le16(entry + 2, CNFATBIN_OFK_CUDA);
		write_le32(entry + 4, 0);
		write_le64(entry + 8, members[i].string_table_offset);
		write_le64(entry + 16, CNFATBIN_STRINGS_PER_ENTRY);
		write_le64(entry + 24, members[i].image_offset);
		write_le64(entry + 32, (uint64_t)inputs[i].size);
	}
	/* The string tables. */
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < count; i++) {
		uint8_t *table = out + members[i].string_table_offset;

		member_values(&members[i], values);
		for (j = 0; j < CNFATBIN_STRINGS_PER_ENTRY; j++) {
			uint8_t *map = table + j * CNFATBIN_STRING_ENTRY_SIZE;

			write_le64(map, members[i].key_offset[j]);
			write_le64(map + 8, members[i].value_offset[j]);
			write_le64(map + 16, members[i].value_size[j]);
		}
	}
	/* The strings themselves. */
	/* Time: O(strings in the container).  Space: O(1). */
	for (i = 0; i < count; i++) {
		member_values(&members[i], values);
		for (j = 0; j < CNFATBIN_STRINGS_PER_ENTRY; j++) {
			size_t length = strlen(member_keys[j]);

			memcpy(out + members[i].key_offset[j], member_keys[j],
			    length + 1);
		}
		for (j = 0; j < CNFATBIN_STRINGS_PER_ENTRY; j++) {
			size_t length = strlen(values[j]);

			memcpy(out + members[i].value_offset[j], values[j],
			    length + 1);
		}
	}
	/* The images. */
	/* Time: O(total image bytes).  Space: O(1). */
	for (i = 0; i < count; i++) {
		if (inputs[i].size > 0)
			memcpy(out + members[i].image_offset, inputs[i].data,
			    inputs[i].size);
	}
}

enum cnfatbin_error
cnfatbin_write(const struct cnfatbin_input *inputs, size_t count,
    uint8_t **buffer, size_t *size)
{
	struct write_member *members;
	uint64_t total;
	uint8_t *out;
	enum cnfatbin_error err;

	*buffer = NULL;
	*size = 0;
	if (count == 0)
		return CNFATBIN_E_NO_MEMBERS;
	if (count > CNFATBIN_MAX_ENTRIES)
		return CNFATBIN_E_TOO_MANY_ENTRIES;
	members = calloc(count, sizeof(*members));
	if (members == NULL)
		return CNFATBIN_E_NOMEM;
	err = prepare_members(inputs, count, members);
	if (err != CNFATBIN_OK) {
		free(members);
		return err;
	}
	size_container(inputs, count, members, &total);
	/* The writer refuses to write a container that the reader or the
	 * runtime stub would refuse: the same limit, and the same number of
	 * members. */
	if (total > (uint64_t)CNFATBIN_MAX_SIZE) {
		free(members);
		return CNFATBIN_E_OUTPUT_TOO_LARGE;
	}
	if (total > (uint64_t)SIZE_MAX) {
		free(members);
		return CNFATBIN_E_NOMEM;
	}
	out = calloc(1, (size_t)total);
	if (out == NULL) {
		free(members);
		return CNFATBIN_E_NOMEM;
	}
	write_container(inputs, count, members, out, total);

	free(members);
	*buffer = out;
	*size = (size_t)total;
	return CNFATBIN_OK;
}
void
cnfatbin_buffer_free(uint8_t *buffer, size_t size)
{
	(void)size;
	free(buffer);
}
