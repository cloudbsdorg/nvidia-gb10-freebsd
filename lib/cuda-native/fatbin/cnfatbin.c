/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin.c - the cuda-native fatbin container, the parts both of its
 * sides use: the table of errors, the names of the kinds, the magic check
 * and the digest.  The reader is cnfatbin_reader.c, the writer is
 * cnfatbin_writer.c and the bound of a read is cnfatbin_bound.c.
 */
#include <stdio.h>
#include <string.h>

#include "cnfatbin.h"
#include "cn_names.h"

/*
 * Every way a container can be refused: the short name the tools print and
 * the message they print with it.  One table, so the two cannot disagree,
 * and one entry per code, so a code cannot lose its name or its message.
 * The shape of an entry is the one of cn_names.h, which libnvrm's table of
 * reasons uses too.
 */
static const struct cn_name_entry error_table[] = {
	[CNFATBIN_OK] = { "ok", "no error" },
	[CNFATBIN_E_SHORT_INPUT] = {
		"short-input", "input is shorter than the container header" },
	[CNFATBIN_E_BAD_MAGIC] = { "bad-magic", "bad container magic" },
	[CNFATBIN_E_BAD_VERSION] = {
		"bad-version", "unknown container version" },
	[CNFATBIN_E_SIZE_TOO_LARGE] = {
		"size-too-large", "container size is larger than the input" },
	[CNFATBIN_E_TOO_MANY_ENTRIES] = {
		"too-many-entries", "too many entries in the container" },
	[CNFATBIN_E_ENTRIES_OUT_OF_RANGE] = {
		"entries-out-of-range", "the entries table is out of range" },
	[CNFATBIN_E_IMAGE_OUT_OF_RANGE] = {
		"image-out-of-range", "a member image is out of range" },
	[CNFATBIN_E_STRING_OUT_OF_RANGE] = {
		"string-out-of-range", "a member string is out of range" },
	[CNFATBIN_E_STRING_NOT_TERMINATED] = {
		"string-not-terminated",
		"a member string value is not NUL terminated" },
	[CNFATBIN_E_BAD_IMAGE_KIND] = {
		"bad-image-kind",
		"a member has an image kind other than PTX, cubin or none" },
	[CNFATBIN_E_BAD_OFFLOAD_KIND] = {
		"bad-offload-kind",
		"a member has an unsupported offload kind" },
	[CNFATBIN_E_SHA256_FORMAT] = {
		"sha256-format", "a member sha256 is not 64 hexadecimal digits" },
	[CNFATBIN_E_SHA256_MISMATCH] = {
		"sha256-mismatch", "a member sha256 does not match its image" },
	[CNFATBIN_E_VALUE_TOO_LONG] = {
		"value-too-long",
		"a member value is longer than the field it belongs to" },
	[CNFATBIN_E_HASH_BUDGET] = {
		"hash-budget",
		"the container asks for more hashing than its size allows" },
	[CNFATBIN_E_OUTPUT_TOO_LARGE] = {
		"output-too-large", "the container to write is larger than the limit" },
	[CNFATBIN_E_NO_MEMBERS] = {
		"no-members", "the container has no members" },
	[CNFATBIN_E_NOMEM] = { "nomem", "host memory exhausted" }
};

_Static_assert(sizeof(error_table) / sizeof(error_table[0]) == CNFATBIN_ERROR_COUNT,
    "the error table must have one entry for every error code");

const char *
cnfatbin_strerror(enum cnfatbin_error err)
{
	if (!cn_name_code_valid((int)err, CNFATBIN_ERROR_COUNT))
		return "unknown error";
	return error_table[err].text;
}

const char *
cnfatbin_error_name(enum cnfatbin_error err)
{
	if (!cn_name_code_valid((int)err, CNFATBIN_ERROR_COUNT))
		return "unknown";
	return error_table[err].id;
}

const char *
cnfatbin_image_kind_name(uint16_t image_kind)
{
	switch (image_kind) {
	case CNFATBIN_IMG_NONE:
		return "none";
	case CNFATBIN_IMG_PTX:
		return "ptx";
	case CNFATBIN_IMG_CUBIN:
		return "cubin";
	default:
		return "unknown";
	}
}

const char *
cnfatbin_offload_kind_name(uint16_t offload_kind)
{
	switch (offload_kind) {
	case CNFATBIN_OFK_NONE:
		return "none";
	case CNFATBIN_OFK_CUDA:
		return "cuda";
	default:
		return "unknown";
	}
}

int
cnfatbin_has_magic(const uint8_t *data, size_t size)
{
	if (data == NULL || size < 4)
		return 0;
	return data[0] == CNFATBIN_MAGIC_0 && data[1] == CNFATBIN_MAGIC_1 &&
	    data[2] == CNFATBIN_MAGIC_2 && data[3] == CNFATBIN_MAGIC_3;
}

size_t
cnfatbin_select(const struct cnfatbin_candidate *list, size_t count,
    unsigned int device_sm)
{
	size_t best = CNFATBIN_NO_CANDIDATE;
	unsigned int best_sm = 0;

	for (size_t i = 0; i < count; i++) {
		if (list[i].is_cubin) {
			if (list[i].sm == device_sm)
				return (i);
			continue;
		}
		if (list[i].sm > device_sm ||
		    (best != CNFATBIN_NO_CANDIDATE && list[i].sm <= best_sm) ||
		    (list[i].suffix != 0 && list[i].sm != device_sm))
			continue;
		best = i;
		best_sm = list[i].sm;
	}
	return (best);
}

size_t
cnfatbin_ptx_notes(const struct cnfatbin_candidate *list, size_t count, unsigned int device_sm, char *out, size_t cap)
{
	size_t used = 0;

	if (cap == 0)
		return (0);
	out[0] = '\0';
	for (size_t i = 0; i < count && used + 1 < cap; i++) {
		const char *why;
		int n;

		if (list[i].is_cubin || list[i].sm == 0)
			continue;
		if (list[i].suffix != 0 && list[i].sm != device_sm)
			why = "is for exactly that capability and for no other card (a suffixed target)";
		else if (list[i].sm > device_sm)
			why = "is for a newer capability";
		else
			continue;
		n = snprintf(out + used, cap - used, "%sptx sm_%u%.*s %s", used != 0 ? "; " : "", list[i].sm,
		    list[i].suffix != 0 ? 1 : 0, &list[i].suffix, why);
		if (n < 0)
			break;
		used = (size_t)n >= cap - used ? cap - 1 : used + (size_t)n;
	}
	return (used);
}

size_t
cnfatbin_fit_reason(char *out, size_t cap, const char *head, const char *middle, const char *tail)
{
	static const char dots[] = "...";
	size_t head_len = strlen(head), mid_len = strlen(middle), tail_len = strlen(tail), room;

	if (cap == 0)
		return (0);
	if (tail_len >= cap) {
		tail += tail_len - (cap - 1);
		tail_len = cap - 1;
	}
	room = cap - 1 - tail_len;
	if (head_len > room)
		head_len = room;
	room -= head_len;
	if (mid_len > room) {
		mid_len = room > sizeof(dots) - 1 ? room - (sizeof(dots) - 1) : 0;
		memcpy(out + head_len, middle, mid_len);
		memcpy(out + head_len + mid_len, dots, room - mid_len < sizeof(dots) - 1 ? room - mid_len : sizeof(dots) - 1);
		mid_len = room;
	} else
		memcpy(out + head_len, middle, mid_len);
	memcpy(out, head, head_len);
	memcpy(out + head_len + mid_len, tail, tail_len);
	out[head_len + mid_len + tail_len] = '\0';
	return (head_len + mid_len + tail_len);
}
