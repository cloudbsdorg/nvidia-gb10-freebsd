/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_value_rules.c - the value rules the writer limits and the error table
 */
/* The value rules: a value that does not fit the field it belongs to, a
 * digest that is not a digest, a key we do not know and two members that
 * name the same image. */
static void
check_value_rules(void)
{
	const struct test_case *c;

	c = find_case("value-too-long");
	if (c == NULL) {
		bad("a value longer than the field it belongs to is refused");
	} else
		expect_error("a value longer than the field it belongs to is refused",
		    c->data, c->size,
		    "a member value is longer than the field it belongs to");
	c = find_case("digest-too-long");
	if (c == NULL) {
		bad("a digest that is not 64 hexadecimal digits is refused");
	} else
		expect_error("a digest that is not 64 hexadecimal digits is refused",
		    c->data, c->size,
		    "a member sha256 is not 64 hexadecimal digits");
	c = find_case("unknown-long-key");
	if (c == NULL) {
		bad("a key we do not know with a long value is ignored");
	} else
		expect_ok("a key we do not know with a long value is ignored",
		    c->data, c->size);
	c = find_case("many-strings");
	if (c == NULL) {
		bad("an entry with more strings than we know still opens");
	} else
		expect_ok("an entry with more strings than we know still opens",
		    c->data, c->size);
	c = find_case("overlapping-images");
	if (c == NULL) {
		bad("a container that asks for more hashing than its size allows "
		    "is refused");
	} else
		expect_error("a container that asks for more hashing than its size "
		    "allows is refused", c->data, c->size,
		    "the container asks for more hashing than its size allows");
}

/*
 * The writer refuses to write a container the reader or the runtime would
 * refuse.
 */
static void
check_writer_limits(void)
{
	struct cnfatbin_input input;
	uint8_t *buffer = NULL;
	size_t size = 0;
	uint8_t *big = NULL;

	memset(&input, 0, sizeof(input));
	input.kind = CNFATBIN_KIND_PTX;
	input.sm = 120;
	input.data = (const uint8_t *)"payload";
	input.size = 7;
	if (cnfatbin_write(&input, 0, &buffer, &size) ==
	    CNFATBIN_E_NO_MEMBERS)
		ok("the writer refuses a container with no members");
	else
		bad("the writer refuses a container with no members");
	if (cnfatbin_write(&input, CNFATBIN_MAX_ENTRIES + 1, &buffer, &size) ==
	    CNFATBIN_E_TOO_MANY_ENTRIES)
		ok("the writer refuses a container with too many members");
	else
		bad("the writer refuses a container with too many members");
	big = malloc(CNFATBIN_MAX_SIZE + 1);
	if (big == NULL) {
		bad("the writer refuses a container larger than the limit");
		return;
	}
	memset(big, 'z', CNFATBIN_MAX_SIZE + 1);
	input.data = big;
	input.size = CNFATBIN_MAX_SIZE + 1;
	if (cnfatbin_write(&input, 1, &buffer, &size) ==
	    CNFATBIN_E_OUTPUT_TOO_LARGE)
		ok("the writer refuses a container larger than the limit");
	else
		bad("the writer refuses a container larger than the limit");
	free(big);
}

/*
 * Every error code has a short name and a message of its own.
 */
static void
check_error_table(void)
{
	int code;
	int good = 1;

	for (code = 0; code < CNFATBIN_ERROR_COUNT; code++) {
		if (strcmp(cnfatbin_error_name(code), "unknown") == 0 ||
		    strcmp(cnfatbin_strerror(code), "unknown error") == 0)
			good = 0;
	}
	if (good)
		ok("every error code has a short name and a message");
	else
		bad("every error code has a short name and a message");
}

/*
 * Write the crafted containers into a directory, so that a shell test can
 * drive the tools over them.
 */
static int
write_cases(const char *directory)
{
	size_t i;

	for (i = 0; i < case_count; i++) {
		char path[1024];
		FILE *stream;

		snprintf(path, sizeof(path), "%s/%s.bin", directory,
		    cases[i].name);
		stream = fopen(path, "wb");
		if (stream == NULL) {
			fprintf(stderr, "cannot write %s\n", path);
			return 1;
		}
		if (fwrite(cases[i].data, 1, cases[i].size, stream) !=
		    cases[i].size) {
			fclose(stream);
			fprintf(stderr, "cannot write %s\n", path);
			return 1;
		}
		fclose(stream);
	}
	return 0;
}
