/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_round_trip.c - the round trip and the short header image string kind and sha256 errors
 */
/* The writer and the reader must agree on every field. */
static void
check_round_trip(const uint8_t *container, size_t size, size_t members,
    size_t ptx_size)
{
	/* What every member must say, in the order they were written. */
	static const uint16_t kinds[3] = {
		CNFATBIN_IMG_PTX, CNFATBIN_IMG_PTX, CNFATBIN_IMG_CUBIN
	};
	static const char *const archs[3] = {
		"sm_120", "sm_121a", "sm_120"
	};
	static const char *const formats[3] = {
		CNFATBIN_FORMAT_PTX, CNFATBIN_FORMAT_PTX, CNFATBIN_FORMAT_CUBIN
	};
	struct cnfatbin_container opened;
	int good;
	size_t i;

	if (cnfatbin_open(container, size, &opened) != CNFATBIN_OK) {
		bad("the writer and the reader agree on every field");
		return;
	}
	good = opened.entries_count == members;
	good = good && opened.version == CNFATBIN_VERSION;
	good = good && opened.members[0].image_size == ptx_size;
	good = good && strcmp(opened.members[0].triple, CNFATBIN_TRIPLE) == 0;
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < 3; i++) {
		good = good && opened.members[i].image_kind == kinds[i];
		good = good && strcmp(opened.members[i].arch, archs[i]) == 0;
		good = good && opened.members[i].has_format;
		good = good && strcmp(opened.members[i].format, formats[i]) == 0;
		good = good && opened.members[i].has_sha256;
	}
	cnfatbin_close(&opened);
	if (good)
		ok("the writer and the reader agree on every field");
	else
		bad("the writer and the reader agree on every field");
}

/* A short input is refused before anything is read. */
static void
check_short_input(const uint8_t *container)
{
	uint8_t *short_input = malloc(8);

	expect_error("a short input is refused", container, 8,
	    "input is shorter than the container header");
	if (short_input == NULL) {
		bad("the short input case is kept");
		return;
	}
	memcpy(short_input, container, 8);
	add_case("short", short_input, 8);
}

/* The header cases: the magic, the version, the size and the entries. */
static void
check_header_errors(const uint8_t *container, size_t size)
{
	expect_crafted("a bad magic is refused", container, size, CRAFT_MAGIC,
	    "bad container magic");
	expect_crafted("an unknown version is refused", container, size,
	    CRAFT_VERSION, "unknown container version");
	expect_crafted("a size larger than the input is refused", container, size,
	    CRAFT_SIZE, "container size is larger than the input");
	expect_crafted("an entries table outside the container is refused",
	    container, size, CRAFT_ENTRIES_OUT,
	    "the entries table is out of range");
	expect_crafted("an entries table before the header is refused", container,
	    size, CRAFT_ENTRIES_EARLY, "the entries table is out of range");
	expect_crafted("too many entries are refused", container, size,
	    CRAFT_TOO_MANY, "too many entries in the container");
}

/* The image cases: an image that leaves the container. */
static void
check_image_errors(const uint8_t *container, size_t size)
{
	expect_crafted("an image outside the container is refused", container,
	    size, CRAFT_IMAGE_OUT, "a member image is out of range");
	expect_crafted("an image offset and size that overflow are refused",
	    container, size, CRAFT_IMAGE_OVERFLOW,
	    "a member image is out of range");
}

/* The string cases: a string that leaves the container. */
static void
check_string_errors(const uint8_t *container, size_t size)
{
	expect_crafted("a string outside the container is refused", container,
	    size, CRAFT_STRING_OUT, "a member string is out of range");
	expect_crafted("a value that is not NUL terminated is refused",
	    container, size, CRAFT_STRING_VALUE,
	    "a member string value is not NUL terminated");
}

/* The kind cases: an image or offload kind we do not carry. */
static void
check_kind_errors(const uint8_t *container, size_t size)
{
	expect_crafted("an unknown image kind is refused", container, size,
	    CRAFT_IMAGE_KIND,
	    "a member has an image kind other than PTX, cubin or none");
	expect_crafted("an unknown offload kind is refused", container, size,
	    CRAFT_OFFLOAD_KIND,
	    "a member has an unsupported offload kind");
}

/* The digest cases: a sha256 that is not a digest of the image. */
static void
check_sha256_errors(const uint8_t *container, size_t size)
{
	expect_crafted("a sha256 that is not hexadecimal is refused", container,
	    size, CRAFT_SHA256_TEXT,
	    "a member sha256 is not 64 hexadecimal digits");
	expect_crafted("a sha256 that does not match is refused", container, size,
	    CRAFT_SHA256_SUM, "a member sha256 does not match its image");
}
