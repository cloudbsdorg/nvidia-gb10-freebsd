/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_refusals.c - the broken containers and the messages the reader promises
 */
/*
 * Check that one broken container is refused with the message the case
 * expects.  The message is the oracle of the case.
 */
static void
expect_error(const char *name, const uint8_t *data, size_t size,
    const char *message)
{
	enum cnfatbin_error got = open_copy(data, size);

	if (got != CNFATBIN_OK && strcmp(cnfatbin_strerror(got), message) == 0)
		ok(name);
	else
		bad(name);
}

/*
 * Find the string record of the first member whose value is the given text,
 * and return its offset in the buffer.  The test looks at the container the
 * way the format documents it, so it can break one value on purpose.
 */
static long
find_string_record(const uint8_t *data, size_t size, const char *text)
{
	uint64_t entries_offset = get_le64(data + 16);
	uint64_t string_offset = get_le64(data + entries_offset + 8);
	uint64_t num_strings = get_le64(data + entries_offset + 16);
	size_t text_length = strlen(text);
	uint64_t i;

	/* Time: O(strings in the first entry).  Space: O(1). */
	for (i = 0; i < num_strings; i++) {
		const uint8_t *record = data + string_offset + i * 24;
		uint64_t value_offset = get_le64(record + 8);

		if (value_offset + text_length > size)
			continue;
		if (memcmp(data + value_offset, text, text_length) == 0)
			return (long)(string_offset + i * 24);
	}
	return -1;
}

/* The offset of the value a string record points at. */
static long
value_offset_of(const uint8_t *data, long record)
{
	return (long)get_le64(data + record + 8);
}

/* What one crafted container breaks. */
enum craft {
	CRAFT_MAGIC,		/* the magic bytes are wrong */
	CRAFT_VERSION,		/* the version is one the reader does not know */
	CRAFT_SIZE,		/* the header claims more than the input holds */
	CRAFT_ENTRIES_OUT,	/* the entries table lies outside the container */
	CRAFT_ENTRIES_EARLY,	/* the entries table starts before the header */
	CRAFT_TOO_MANY,		/* the container claims more entries than it may */
	CRAFT_IMAGE_OUT,	/* an image lies outside the container */
	CRAFT_IMAGE_OVERFLOW,	/* an image offset and size overflow */
	CRAFT_IMAGE_KIND,	/* the image kind is one we do not carry */
	CRAFT_OFFLOAD_KIND,	/* the offload kind is not CUDA */
	CRAFT_STRING_OUT,	/* a string lies outside the container */
	CRAFT_STRING_VALUE,	/* a value has no NUL inside its range */
	CRAFT_SHA256_TEXT,	/* the sha256 is not hexadecimal */
	CRAFT_SHA256_SUM	/* the sha256 does not match the image */
};

/*
 * Break one string of the container: the record whose value is the triple
 * or the digest of the first member.  Returns 0 when the container has no
 * such string, so the case can fail instead of passing by accident.
 */
static int
break_string(uint8_t *broken, size_t size, enum craft way,
    const char *computed)
{
	const char *text = CNFATBIN_TRIPLE;
	long record;
	long value;

	if (way != CRAFT_STRING_OUT)
		text = computed;
	record = find_string_record(broken, size, text);
	if (record < 0)
		return 0;
	value = value_offset_of(broken, record);
	switch (way) {
	case CRAFT_STRING_OUT:
		/* The key of the string points outside the container. */
		put_le64(broken + record, (uint64_t)size + 16);
		break;
	case CRAFT_STRING_VALUE:
		/* Take the NUL away and let the range cover it. */
		broken[value + 64] = 'A';
		put_le64(broken + record + 16, 65);
		break;
	case CRAFT_SHA256_TEXT:
		broken[value] = 'Z';
		break;
	case CRAFT_SHA256_SUM:
		/* A different hexadecimal digit, same length. */
		broken[value] = computed[0] == '0' ? '1' : '0';
		break;
	default:
		break;
	}
	return 1;
}

/*
 * The file name of a crafted case.  The shell test drives the tools over
 * these files, so the name is the one the case is known by.
 */
static const char *
craft_file_name(enum craft way)
{
	switch (way) {
	case CRAFT_MAGIC:
		return "magic";
	case CRAFT_VERSION:
		return "version";
	case CRAFT_SIZE:
		return "size";
	case CRAFT_ENTRIES_OUT:
		return "entries";
	case CRAFT_ENTRIES_EARLY:
		return "entries-early";
	case CRAFT_TOO_MANY:
		return "many";
	case CRAFT_IMAGE_OUT:
		return "image";
	case CRAFT_IMAGE_OVERFLOW:
		return "image-overflow";
	case CRAFT_IMAGE_KIND:
		return "kind";
	case CRAFT_OFFLOAD_KIND:
		return "offload";
	case CRAFT_STRING_OUT:
		return "string";
	case CRAFT_STRING_VALUE:
		return "unterminated";
	case CRAFT_SHA256_TEXT:
		return "hash-format";
	case CRAFT_SHA256_SUM:
		return "hash-mismatch";
	}
	return "unknown";
}

/*
 * Craft a container for one error case: take a copy of a good container,
 * break it in the way the case names and check that the reader refuses it
 * with the message the case expects.  The broken container is kept, so that
 * --write-cases writes it and a shell test can drive the tools over it.
 */
static void
expect_crafted(const char *name, const uint8_t *container, size_t size,
    enum craft way, const char *message)
{
	char computed[CNFATBIN_SHA256_HEX_MAX + 1];
	uint8_t *broken;
	uint64_t entries_offset;

	/* The digest of the first member: three of the cases break it. */
	cnfatbin_sha256_hex(container + get_le64(container + 32 + 24),
	    (size_t)get_le64(container + 32 + 32), computed);
	broken = copy_bytes(container, size);
	if (broken == NULL) {
		bad(name);
		return;
	}
	entries_offset = get_le64(broken + 16);
	switch (way) {
	case CRAFT_MAGIC:
		broken[1] ^= 0xff;
		break;
	case CRAFT_VERSION:
		put_le32(broken + 4, CNFATBIN_VERSION + 1);
		break;
	case CRAFT_SIZE:
		put_le64(broken + 8, (uint64_t)size + 1);
		break;
	case CRAFT_ENTRIES_OUT:
		put_le64(broken + 16, (uint64_t)size + 8);
		break;
	case CRAFT_ENTRIES_EARLY:
		put_le64(broken + 16, 0);
		break;
	case CRAFT_TOO_MANY:
		put_le64(broken + 24, CNFATBIN_MAX_ENTRIES + 1);
		break;
	case CRAFT_IMAGE_OUT:
		put_le64(broken + entries_offset + 24, (uint64_t)size - 4);
		put_le64(broken + entries_offset + 32, 8);
		break;
	case CRAFT_IMAGE_OVERFLOW:
		/* An offset and a size that overflow. */
		put_le64(broken + entries_offset + 24, UINT64_MAX - 3);
		put_le64(broken + entries_offset + 32, 8);
		break;
	case CRAFT_IMAGE_KIND:
		broken[entries_offset] = 1;
		break;
	case CRAFT_OFFLOAD_KIND:
		broken[entries_offset + 2] = 1;
		break;
	case CRAFT_STRING_OUT:
	case CRAFT_STRING_VALUE:
	case CRAFT_SHA256_TEXT:
	case CRAFT_SHA256_SUM:
		if (!break_string(broken, size, way, computed)) {
			bad(name);
			free(broken);
			return;
		}
		break;
	}
	expect_error(name, broken, size, message);
	add_case(craft_file_name(way), broken, size);
}
