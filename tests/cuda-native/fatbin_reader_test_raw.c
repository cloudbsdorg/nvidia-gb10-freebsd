/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_raw.c - the raw builder and the table of the cases
 */
/* A container without our own keys is still readable. */
static void
check_without_our_keys(const uint8_t *container, size_t size)
{
	struct cnfatbin_container opened;
	uint64_t entries_offset;
	uint8_t *broken;
	uint64_t i;
	int good;

	broken = copy_bytes(container, size);
	if (broken == NULL) {
		bad("a container without our keys is readable");
		return;
	}
	entries_offset = get_le64(broken + 16);
	/* Say that every entry holds only the two LLVM keys. */
	/* Time: O(entries in the container).  Space: O(1). */
	for (i = 0; i < 3; i++) {
		uint64_t entry = entries_offset + i * CNFATBIN_ENTRY_SIZE;

		put_le64(broken + entry + 16, 2);
	}
	if (cnfatbin_open(broken, size, &opened) == CNFATBIN_OK) {
		good = opened.entries_count == 3;
		good = good && !opened.members[0].has_format;
		good = good && !opened.members[0].has_sha256;
		good = good && opened.members[0].arch[0] != '\0';
		cnfatbin_close(&opened);
		if (good)
			ok("a container without our keys is readable");
		else
			bad("a container without our keys is readable");
	} else
		bad("a container without our keys is readable");
	free(broken);
}

/*
 * Check that one container opens.  The case names what it expects.
 */
static void
expect_ok(const char *name, const uint8_t *data, size_t size)
{
	if (open_copy(data, size) == CNFATBIN_OK)
		ok(name);
	else
		bad(name);
}

/*
 * A kind of none is a kind the writer did not name: LLVM's own packager
 * writes it, so a reader accepts it.  Every other kind is refused.
 */
static void
check_kind_none(const uint8_t *container, size_t size)
{
	uint8_t *broken = copy_bytes(container, size);
	uint64_t entries_offset;

	if (broken == NULL) {
		bad("a member whose kinds are none is accepted");
		return;
	}
	entries_offset = get_le64(broken + 16);
	put_le16(broken + entries_offset, CNFATBIN_IMG_NONE);
	put_le16(broken + entries_offset + 2, CNFATBIN_OFK_NONE);
	expect_ok("a member whose kinds are none is accepted", broken, size);
	free(broken);
}

/*
 * A container the test builds by hand: the members carry the strings they
 * name and the image they hold, and the layout is the one the format
 * documents.  The caller frees the result with free().
 */
#define RAW_MAX_STRINGS 20
#define RAW_MAX_MEMBERS 4

struct raw_string {
	const char *key;
	const uint8_t *value;
	size_t value_size;
};

struct raw_member {
	size_t string_count;
	struct raw_string strings[RAW_MAX_STRINGS];
	const uint8_t *image;
	size_t image_size;
};

static uint8_t *
build_raw(const struct raw_member *members, size_t count, size_t *size)
{
	uint64_t table_offset[RAW_MAX_MEMBERS];
	uint64_t image_offset[RAW_MAX_MEMBERS];
	uint64_t key_offset[RAW_MAX_MEMBERS][RAW_MAX_STRINGS];
	uint64_t value_offset[RAW_MAX_MEMBERS][RAW_MAX_STRINGS];
	uint64_t cursor = CNFATBIN_HEADER_SIZE +
	    (uint64_t)count * CNFATBIN_ENTRY_SIZE;
	uint64_t total;
	uint8_t *out;
	size_t i, j;

	for (i = 0; i < count; i++) {
		table_offset[i] = cursor;
		cursor += (uint64_t)members[i].string_count *
		    CNFATBIN_STRING_ENTRY_SIZE;
	}
	for (i = 0; i < count; i++) {
		for (j = 0; j < members[i].string_count; j++) {
			key_offset[i][j] = cursor;
			cursor += (uint64_t)strlen(members[i].strings[j].key) + 1;
			value_offset[i][j] = cursor;
			cursor += (uint64_t)members[i].strings[j].value_size + 1;
		}
	}
	for (i = 0; i < count; i++) {
		cursor = (cursor + CNFATBIN_ALIGNMENT - 1) &
		    ~(uint64_t)(CNFATBIN_ALIGNMENT - 1);
		image_offset[i] = cursor;
		cursor += (uint64_t)members[i].image_size;
	}
	total = (cursor + CNFATBIN_ALIGNMENT - 1) &
	    ~(uint64_t)(CNFATBIN_ALIGNMENT - 1);
	out = calloc(1, (size_t)total);
	if (out == NULL)
		return NULL;
	memcpy(out, "\x10\xff\x10\xad", 4);
	put_le32(out + 4, CNFATBIN_VERSION);
	put_le64(out + 8, total);
	put_le64(out + 16, CNFATBIN_HEADER_SIZE);
	put_le64(out + 24, count);
	for (i = 0; i < count; i++) {
		uint8_t *entry = out + CNFATBIN_HEADER_SIZE +
		    i * CNFATBIN_ENTRY_SIZE;
		uint8_t *table = out + table_offset[i];

		put_le16(entry, CNFATBIN_IMG_PTX);
		put_le16(entry + 2, CNFATBIN_OFK_CUDA);
		put_le32(entry + 4, 0);
		put_le64(entry + 8, table_offset[i]);
		put_le64(entry + 16, members[i].string_count);
		put_le64(entry + 24, image_offset[i]);
		put_le64(entry + 32, members[i].image_size);
		for (j = 0; j < members[i].string_count; j++) {
			uint8_t *record = table + j * CNFATBIN_STRING_ENTRY_SIZE;

			put_le64(record, key_offset[i][j]);
			put_le64(record + 8, value_offset[i][j]);
			put_le64(record + 16, members[i].strings[j].value_size);
		}
	}
	/* The strings themselves, packed one after the other. */
	for (i = 0; i < count; i++) {
		for (j = 0; j < members[i].string_count; j++) {
			size_t key_length = strlen(members[i].strings[j].key);

			memcpy(out + key_offset[i][j], members[i].strings[j].key,
			    key_length + 1);
			memcpy(out + value_offset[i][j], members[i].strings[j].value,
			    members[i].strings[j].value_size);
			out[value_offset[i][j] + members[i].strings[j].value_size] =
			    '\0';
		}
	}
	/* The images. */
	for (i = 0; i < count; i++) {
		if (members[i].image_size > 0)
			memcpy(out + image_offset[i], members[i].image,
			    members[i].image_size);
	}
	*size = (size_t)total;
	return out;
}

/* One container the test built by hand. */
struct test_case {
	const char *name;
	uint8_t *data;
	size_t size;
};

#define MAX_CASES 32

static struct test_case cases[MAX_CASES];
static size_t case_count;
