/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvfatbin_args.c - the argument checks of the nvfatbin tool: the UTF-8
 * validation of an argument and the parse of one image specification, in
 * either of its two forms (--image3 and --image).
 */
#include <stdlib.h>
#include <string.h>

#include "cntool.h"
#include "cnfatbin.h"
#include "nvfatbin_args.h"


/*
 * How much of a UTF-8 sequence is still to come, and the range the next
 * byte must be in.
 */
struct utf8_state {
	unsigned int left;
	unsigned int low;
	unsigned int high;
};

/*
 * Start a UTF-8 sequence: set how many continuation bytes are needed and
 * the range the first of them must be in.  Returns 0 when the byte is a
 * valid lead byte and 2 when it is not.
 */
static int
start_sequence(struct utf8_state *state, unsigned int byte)
{
	if (byte >= 0xc2 && byte <= 0xdf) {
		state->left = 1;
		state->low = 0x80;
		state->high = 0xbf;
	} else if (byte == 0xe0) {
		state->left = 2;
		state->low = 0xa0;
		state->high = 0xbf;
	} else if ((byte >= 0xe1 && byte <= 0xec) ||
	    (byte >= 0xee && byte <= 0xef)) {
		state->left = 2;
		state->low = 0x80;
		state->high = 0xbf;
	} else if (byte == 0xed) {
		state->left = 2;
		state->low = 0x80;
		state->high = 0x9f;
	} else if (byte == 0xf0) {
		state->left = 3;
		state->low = 0x90;
		state->high = 0xbf;
	} else if (byte >= 0xf1 && byte <= 0xf3) {
		state->left = 3;
		state->low =  0x80;
		state->high = 0xbf;
	} else if (byte == 0xf4) {
		state->left = 3;
		state->low = 0x80;
		state->high = 0x8f;
	} else
		return 2;
	return 0;
}

/*
 * Take one byte of a UTF-8 string.  Returns 0 when the byte is good, 1
 * when it is a control byte and 2 when the string is not UTF-8.
 */
static int
check_byte(struct utf8_state *state, unsigned int byte)
{
	if (byte < 0x20 || byte == 0x7f)
		return 1;
	if (state->left > 0) {
		if (byte < state->low || byte > state->high)
			return 2;
		state->left--;
		state->low = 0x80;
		state->high = 0xbf;
		return 0;
	}
	if (byte < 0x80)
		return 0;
	return start_sequence(state, byte);
}

/*
 * Is the argument a valid UTF-8 string without control bytes?  Returns 0
 * when it is, 1 when it holds a control byte and 2 when it is not UTF-8.
 */
static int
check_argument(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	struct utf8_state state;

	state.left = 0;
	state.low = 0;
	state.high = 0;
	/* Time: O(argument bytes).  Space: O(1). */
	while (*p != '\0') {
		unsigned int byte = *p++;
		int rc = check_byte(&state, byte);

		if (rc != 0)
			return rc;
	}
	return state.left == 0 ? 0 : 2;
}

void
validate_argument(const char *s, const char *what)
{
	int rc = check_argument(s);

	if (rc == 1)
		cntool_fail(program_name, 2, "control characters in %s are not supported", what);
	if (rc == 2)
		cntool_fail(program_name, 2, "invalid UTF-8 in %s", what);
}

/*
 * The kind of one image: "elf" for a cubin and "ptx" for PTX.  The text
 * between the start of the field and the comma that ends it names it.
 */
static void
parse_image_kind(const char *start, const char *end,
    struct image_spec *image)
{
	size_t length = (size_t)(end - start);

	if (length == 3 && memcmp(start, "elf", 3) == 0)
		image->kind = CNFATBIN_KIND_CUBIN;
	else if (length == 3 && memcmp(start, "ptx", 3) == 0)
		image->kind = CNFATBIN_KIND_PTX;
	else {
		char kind[16];

		if (length >= sizeof(kind))
			length = sizeof(kind) - 1;
		memcpy(kind, start, length);
		kind[length] = '\0';
		cntool_fail(program_name, 2, "unsupported image kind: %s", kind);
	}
}

/*
 * The SM of one image: a decimal number with an optional a or f suffix.
 */
static void
parse_image_sm(const char *start, const char *end, struct image_spec *image)
{
	const char *p = start;

	image->sm = 0;
	/* Time: O(digits).  Space: O(1). */
	while (p < end && *p >= '0' && *p <= '9') {
		if (image->sm > 100000)
			cntool_fail(program_name, 2,
			    "image sm must be a decimal number: %.*s",
			    (int)(end - start), start);
		image->sm = image->sm * 10 + (unsigned int)(*p - '0');
		p++;
	}
	if (p == start)
		cntool_fail(program_name, 2,
		    "image sm must be a decimal number: %.*s",
		    (int)(end - start), start);
	image->suffix = 0;
	if (p < end && (*p == 'a' || *p == 'f')) {
		image->suffix = *p;
		p++;
	}
	if (p != end)
		cntool_fail(program_name, 2,
		    "image sm must be a decimal number: %.*s",
		    (int)(end - start), start);
}

/* Refuse a specification that does not have the shape of its option. */
static void
malformed(const char *option, const char *spec)
{
	cntool_fail(program_name, 2, "malformed %s: %s", option, spec);
}

/* The input file of one image: the rest of the specification after file=. */
static void
parse_image_file(const char *option, const char *spec, const char *rest,
    struct image_spec *image)
{
	const char *file;

	if (strncmp(rest, IMAGE_FIELD_FILE, strlen(IMAGE_FIELD_FILE)) != 0)
		malformed(option, spec);
	file = rest + strlen(IMAGE_FIELD_FILE);
	if (*file == '\0')
		cntool_fail(program_name, 2, "image file is empty");
	image->file = strdup(file);
	if (image->file == NULL)
		cntool_fail(program_name, 1, "host memory exhausted");
}

/*
 * Parse one --image3 argument: kind=KIND,sm=SM,file=INPUT.  The file name
 * may hold commas; the three fields are the first three comma separated
 * parts, and the file name is everything after the "file=" field, which must
 * follow the other fields directly.
 */
void
parse_image3(const char *spec, struct image_spec *image)
{
	const char *rest = spec;
	const char *comma;

	if (strncmp(rest, "kind=", 5) != 0)
		malformed(IMAGE3_OPTION, spec);
	rest += 5;
	comma = strchr(rest, ',');
	if (comma == NULL)
		malformed(IMAGE3_OPTION, spec);
	parse_image_kind(rest, comma, image);
	rest = comma + 1;
	if (strncmp(rest, "sm=", 3) != 0)
		malformed(IMAGE3_OPTION, spec);
	rest += 3;
	comma = strchr(rest, ',');
	if (comma == NULL)
		malformed(IMAGE3_OPTION, spec);
	parse_image_sm(rest, comma, image);
	parse_image_file(IMAGE3_OPTION, spec, comma + 1, image);
}

/*
 * The profiles of the --image form and the kind each names: a real
 * architecture (sm_) is a cubin and a virtual one (compute_) is PTX.
 */
static const struct image_profile {
	const char *prefix;
	int kind;
} image_profiles[] = {
	{ .prefix = "sm_", .kind = CNFATBIN_KIND_CUBIN },
	{ .prefix = "compute_", .kind = CNFATBIN_KIND_PTX },
};

/* The profile of one --image argument: its kind, then its SM. */
static void
parse_image_profile(const char *start, const char *end,
    struct image_spec *image)
{
	size_t length = (size_t)(end - start);
	size_t i;

	/* Time: O(profiles).  Space: O(1). */
	for (i = 0; i < sizeof(image_profiles) / sizeof(image_profiles[0]); i++) {
		size_t prefix = strlen(image_profiles[i].prefix);

		if (length >= prefix &&
		    memcmp(start, image_profiles[i].prefix, prefix) == 0) {
			image->kind = image_profiles[i].kind;
			parse_image_sm(start + prefix, end, image);
			return;
		}
	}
	cntool_fail(program_name, 2, "unsupported image profile: %.*s",
	    (int)length, start);
}

/*
 * Parse one --image argument: profile=sm_SM|compute_SM,file=INPUT.  As in
 * --image3, the file name is everything after the "file=" field, which must
 * follow the other fields directly, and may hold commas.
 */
void
parse_image(const char *spec, struct image_spec *image)
{
	const char *rest = spec;
	const char *comma;

	if (strncmp(rest, "profile=", 8) != 0)
		malformed(IMAGE_OPTION, spec);
	rest += 8;
	comma = strchr(rest, ',');
	if (comma == NULL)
		malformed(IMAGE_OPTION, spec);
	parse_image_profile(rest, comma, image);
	parse_image_file(IMAGE_OPTION, spec, comma + 1, image);
}
