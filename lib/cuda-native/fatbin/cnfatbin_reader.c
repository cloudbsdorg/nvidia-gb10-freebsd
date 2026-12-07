/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_reader.c - the reader of the cuda-native fatbin container.  It
 * validates the whole container before any of it is used and refuses every
 * malformed input with a named error.
 */
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"
#include "cnfatbin_wire.h"

/*
 * The most strings one entry may carry.  It is a limit of the format and
 * not an accident of the reader: a container that asks for more is
 * refused, and a container that carries fewer opens as it is.
 */
#define CNFATBIN_MAX_STRINGS_PER_ENTRY 16384

static int
is_hex64(const char *s)
{
	size_t i;

	/* Time: O(64).  Space: O(1). */
	for (i = 0; i < CNFATBIN_SHA256_HEX_MAX; i++) {
		if ((s[i] < '0' || s[i] > '9') && (s[i] < 'a' || s[i] > 'f'))
			return 0;
	}
	return s[CNFATBIN_SHA256_HEX_MAX] == '\0';
}

/*
 * Is the value at [offset, offset + size) a NUL terminated string?  The
 * bytes of the value hold no NUL, and the byte after them is the NUL that
 * ends it.  A value that holds a NUL is not the value it claims to be, so
 * it is refused.
 */
static int
value_is_terminated(const uint8_t *data, uint64_t total, uint64_t offset,
    uint64_t size)
{
	uint64_t i;

	/* Time: O(value length).  Space: O(1). */
	for (i = offset; i < offset + size; i++) {
		if (data[i] == '\0')
			return 0;
	}
	if (offset + size >= total)
		return 0;
	return data[offset + size] == '\0';
}

/* The keys the reader knows, and the field each one belongs to. */
enum known_key {
	KEY_UNKNOWN,
	KEY_TRIPLE,
	KEY_ARCH,
	KEY_FORMAT,
	KEY_SHA256
};

/*
 * Which key a string record names.  The key must be a NUL terminated
 * string inside the container: a key that lies outside the container, or
 * one that is not terminated, is a malformed container and is refused.  The
 * key is compared where it lies: a key that is longer than the longest key
 * we know, or a key that differs from ours in one byte, is a key we do not
 * know, and a container is not refused for it.
 */
static enum cnfatbin_error
known_key(const uint8_t *data, uint64_t total, uint64_t key_offset,
    enum known_key *which)
{
	static const struct {
		const char *key;
		enum known_key which;
	} table[] = {
		{ CNFATBIN_KEY_TRIPLE, KEY_TRIPLE },
		{ CNFATBIN_KEY_ARCH, KEY_ARCH },
		{ CNFATBIN_KEY_FORMAT, KEY_FORMAT },
		{ CNFATBIN_KEY_SHA256, KEY_SHA256 }
	};
	uint64_t limit, i;
	size_t j;

	*which = KEY_UNKNOWN;
	if (key_offset >= total)
		return CNFATBIN_E_STRING_OUT_OF_RANGE;
	limit = key_offset + CNFATBIN_KEY_MAX + 1;
	if (limit > total)
		limit = total;
	/* Time: O(keys).  Space: O(1). */
	for (i = key_offset; i < limit; i++) {
		if (data[i] != '\0')
			continue;
		for (j = 0; j < sizeof(table) / sizeof(table[0]); j++) {
			size_t length = strlen(table[j].key);

			if (i - key_offset != length)
				continue;
			if (memcmp(data + key_offset, table[j].key, length) != 0)
				continue;
			*which = table[j].which;
			break;
		}
		return CNFATBIN_OK;
	}
	/* No NUL in the window: the key is longer than any key we know, or
	 * it is not terminated at all. */
	if (limit >= total)
		return CNFATBIN_E_STRING_OUT_OF_RANGE;
	return CNFATBIN_OK;
}

/*
 * Copy a value into the field it belongs to.  A value that does not fit
 * the field is refused with its own error and is never truncated.
 */
static enum cnfatbin_error
copy_value(char *field, size_t field_size, const uint8_t *value,
    uint64_t value_size)
{
	if (value_size >= field_size)
		return CNFATBIN_E_VALUE_TOO_LONG;
	memcpy(field, value, (size_t)value_size);
	field[value_size] = '\0';
	return CNFATBIN_OK;
}

/*
 * Read the strings of one entry.  The strings the reader knows go into the
 * member; a string whose key the reader does not know is ignored, and its
 * value may be as long as it likes.
 */
static enum cnfatbin_error
read_entry_strings(const uint8_t *data, uint64_t total, uint64_t string_offset,
    uint64_t num_strings, struct cnfatbin_member *member)
{
	uint64_t i;

	if (num_strings > (uint64_t)total / CNFATBIN_STRING_ENTRY_SIZE)
		return CNFATBIN_E_STRING_OUT_OF_RANGE;
	if (!in_range(string_offset, num_strings * CNFATBIN_STRING_ENTRY_SIZE,
	    total))
		return CNFATBIN_E_STRING_OUT_OF_RANGE;
	/* Time: O(strings in the entry).  Space: O(1). */
	for (i = 0; i < num_strings; i++) {
		const uint8_t *entry = data + string_offset +
		    i * CNFATBIN_STRING_ENTRY_SIZE;
		uint64_t key_offset = read_le64(entry);
		uint64_t value_offset = read_le64(entry + 8);
		uint64_t value_size = read_le64(entry + 16);
		enum known_key which;
		enum cnfatbin_error err;

		if (!in_range(value_offset, value_size, total))
			return CNFATBIN_E_STRING_OUT_OF_RANGE;
		if (!value_is_terminated(data, total, value_offset, value_size))
			return CNFATBIN_E_STRING_NOT_TERMINATED;
		err = known_key(data, total, key_offset, &which);
		if (err != CNFATBIN_OK)
			return err;
		switch (which) {
		case KEY_TRIPLE:
			err = copy_value(member->triple, sizeof(member->triple),
			    data + value_offset, value_size);
			if (err != CNFATBIN_OK)
				return err;
			break;
		case KEY_ARCH:
			err = copy_value(member->arch, sizeof(member->arch),
			    data + value_offset, value_size);
			if (err != CNFATBIN_OK)
				return err;
			break;
		case KEY_FORMAT:
			err = copy_value(member->format, sizeof(member->format),
			    data + value_offset, value_size);
			if (err != CNFATBIN_OK)
				return err;
			member->has_format = 1;
			break;
		case KEY_SHA256:
			/* The digest is exactly 64 hexadecimal digits, and it
			 * is measured before it is copied. */
			if (value_size != CNFATBIN_SHA256_HEX_MAX)
				return CNFATBIN_E_SHA256_FORMAT;
			memcpy(member->sha256, data + value_offset,
			    CNFATBIN_SHA256_HEX_MAX);
			member->sha256[CNFATBIN_SHA256_HEX_MAX] = '\0';
			if (!is_hex64(member->sha256))
				return CNFATBIN_E_SHA256_FORMAT;
			member->has_sha256 = 1;
			break;
		case KEY_UNKNOWN:
			/* A key we do not know: the value is ignored. */
			break;
		}
	}
	return CNFATBIN_OK;
}

static enum cnfatbin_error
read_member(const uint8_t *data, uint64_t total, uint64_t entry_offset,
    struct cnfatbin_member *member)
{
	const uint8_t *entry = data + entry_offset;
	uint64_t string_offset, num_strings, image_offset, image_size;
	enum cnfatbin_error err;

	member->image_kind = read_le16(entry);
	member->offload_kind = read_le16(entry + 2);
	member->flags = read_le32(entry + 4);
	string_offset = read_le64(entry + 8);
	num_strings = read_le64(entry + 16);
	image_offset = read_le64(entry + 24);
	image_size = read_le64(entry + 32);
	member->image_offset = image_offset;
	member->image_size = image_size;
	member->has_format = 0;
	member->has_sha256 = 0;
	member->triple[0] = '\0';
	member->arch[0] = '\0';
	member->format[0] = '\0';
	member->sha256[0] = '\0';

	/* An image kind of none means the writer did not name the kind of the
	 * image; LLVM's own packager writes that.  Every other kind is one we
	 * do not carry. */
	if (member->image_kind != CNFATBIN_IMG_NONE &&
	    member->image_kind != CNFATBIN_IMG_PTX &&
	    member->image_kind != CNFATBIN_IMG_CUBIN)
		return CNFATBIN_E_BAD_IMAGE_KIND;
	if (member->offload_kind != CNFATBIN_OFK_NONE &&
	    member->offload_kind != CNFATBIN_OFK_CUDA)
		return CNFATBIN_E_BAD_OFFLOAD_KIND;
	if (!in_range(image_offset, image_size, total))
		return CNFATBIN_E_IMAGE_OUT_OF_RANGE;
	if (num_strings > CNFATBIN_MAX_STRINGS_PER_ENTRY)
		return CNFATBIN_E_STRING_OUT_OF_RANGE;
	err = read_entry_strings(data, total, string_offset, num_strings,
	    member);
	if (err != CNFATBIN_OK)
		return err;

	if (member->has_sha256) {
		char computed[CNFATBIN_SHA256_HEX_MAX + 1];

		cnfatbin_sha256_hex(data + image_offset, (size_t)image_size,
		    computed);
		if (strcmp(computed, member->sha256) != 0)
			return CNFATBIN_E_SHA256_MISMATCH;
	}
	return CNFATBIN_OK;
}

enum cnfatbin_error
cnfatbin_peek_size(const uint8_t *data, size_t available, uint64_t *size)
{
	if (data == NULL || size == NULL)
		return CNFATBIN_E_SHORT_INPUT;
	if (available < CNFATBIN_HEADER_SIZE)
		return CNFATBIN_E_SHORT_INPUT;
	if (!cnfatbin_has_magic(data, available))
		return CNFATBIN_E_BAD_MAGIC;
	*size = read_le64(data + 8);
	return CNFATBIN_OK;
}

/*
 * The hashing work a container may ask for: the sum of the sizes of the
 * images it names may not be larger than the container itself.  Two
 * members that name the same image range ask for twice the work of one,
 * and a container that asks for more is refused before any digest is
 * computed.
 */
static enum cnfatbin_error
check_hash_budget(const uint8_t *data, uint64_t total, uint64_t entries_offset,
    uint64_t entries_count)
{
	uint64_t sum = 0;
	uint64_t i;

	/* Time: O(entries in the container).  Space: O(1). */
	for (i = 0; i < entries_count; i++) {
		const uint8_t *entry = data + entries_offset +
		    i * CNFATBIN_ENTRY_SIZE;
		uint64_t image_start = read_le64(entry + 24);
		uint64_t image_length = read_le64(entry + 32);

		/* An image that leaves the container is reported by the
		 * reader that reads the member; it is not this check. */
		if (!in_range(image_start, image_length, total))
			continue;
		if (image_length > total - sum)
			return CNFATBIN_E_HASH_BUDGET;
		sum += image_length;
	}
	return CNFATBIN_OK;
}

enum cnfatbin_error
cnfatbin_open(const uint8_t *data, size_t size,
    struct cnfatbin_container *container)
{
	uint64_t total, entries_offset, entries_count;
	size_t i;
	enum cnfatbin_error err;

	memset(container, 0, sizeof(*container));
	if (size < CNFATBIN_HEADER_SIZE)
		return CNFATBIN_E_SHORT_INPUT;
	if (!cnfatbin_has_magic(data, size))
		return CNFATBIN_E_BAD_MAGIC;
	container->version = read_le32(data + 4);
	if (container->version != CNFATBIN_VERSION)
		return CNFATBIN_E_BAD_VERSION;
	total = read_le64(data + 8);
	if (total > (uint64_t)size)
		return CNFATBIN_E_SIZE_TOO_LARGE;
	entries_offset = read_le64(data + 16);
	entries_count = read_le64(data + 24);
	if (entries_count > CNFATBIN_MAX_ENTRIES)
		return CNFATBIN_E_TOO_MANY_ENTRIES;
	if (entries_offset < CNFATBIN_HEADER_SIZE)
		return CNFATBIN_E_ENTRIES_OUT_OF_RANGE;
	if (entries_count > (uint64_t)size / CNFATBIN_ENTRY_SIZE)
		return CNFATBIN_E_ENTRIES_OUT_OF_RANGE;
	if (!in_range(entries_offset, entries_count * CNFATBIN_ENTRY_SIZE,
	    total))
		return CNFATBIN_E_ENTRIES_OUT_OF_RANGE;

	container->data = data;
	container->size = size;
	container->entries_count = entries_count;
	if (entries_count == 0)
		return CNFATBIN_OK;
	/* The hashing work is checked before any member is read, so that a
	 * container that asks for more work than its size allows never has
	 * a digest computed. */
	err = check_hash_budget(data, total, entries_offset, entries_count);
	if (err != CNFATBIN_OK)
		return err;
	container->members = calloc((size_t)entries_count,
	    sizeof(*container->members));
	if (container->members == NULL) {
		container->entries_count = 0;
		return CNFATBIN_E_NOMEM;
	}
	/* Time: O(entries in the container).  Space: O(entries). */
	for (i = 0; i < (size_t)entries_count; i++) {
		err = read_member(data, total,
		    entries_offset + (uint64_t)i * CNFATBIN_ENTRY_SIZE,
		    &container->members[i]);
		if (err != CNFATBIN_OK) {
			cnfatbin_close(container);
			return err;
		}
	}
	return CNFATBIN_OK;
}

void
cnfatbin_close(struct cnfatbin_container *container)
{
	free(container->members);
	container->members = NULL;
	container->entries_count = 0;
	container->data = NULL;
	container->size = 0;
}
