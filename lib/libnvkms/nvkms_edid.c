/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_edid.c - the EDID of a connector: the bytes the driver reported and
 *   what was read out of them (the manufacturer, the product code, the
 *   product name, the serial number, the week and the year).
 *
 * The EDID is the display's own description of itself.  Every field read
 * here is read from the bytes; nothing is invented.  A field the bytes do
 * not carry keeps its empty value.
 */

#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "nvkms_backend.h"
#include "nvkms_text.h"

/* The fixed part of an EDID: the header, the manufacturer, the product code,
 * the serial number, the week, the year and the four descriptor blocks. */
#define EDID_YEAR_EPOCH			1990
#define EDID_MANUFACTURER_OFFSET	8
#define EDID_PRODUCT_ID_OFFSET	10
#define EDID_SERIAL_OFFSET	12
#define EDID_WEEK_OFFSET	16
#define EDID_YEAR_OFFSET	17
#define EDID_DESCRIPTOR_OFFSET	54
#define EDID_DESCRIPTOR_SIZE	18
#define EDID_DESCRIPTOR_COUNT	4
/* The tag of a descriptor that names the monitor, and the length of the
 * name in it, after the descriptor tag and flags. */
#define EDID_TAG_MONITOR_NAME	0xfc
#define EDID_NAME_LENGTH	13
#define EDID_NAME_OFFSET	5

/* The manufacturer code is three letters of five bits each, the letters
 * counted from '@'. */
#define EDID_MANUFACTURER_LETTER_MIN	'A'
#define EDID_MANUFACTURER_LETTER_MAX	'Z'
#define EDID_MANUFACTURER_BITS		5
#define EDID_MANUFACTURER_MASK		0x1f
#define EDID_MANUFACTURER_LETTERS	3
/* A descriptor block starts with three zero bytes and the tag of what it
 * holds. */
#define EDID_DESCRIPTOR_TAG_OFFSET	3
/* The serial number contains two little-endian 16-bit words. */
#define EDID_SERIAL_WORD_BYTES		sizeof(uint16_t)
#define EDID_SERIAL_WORD_BITS		(EDID_SERIAL_WORD_BYTES * CHAR_BIT)

static uint16_t
edid_le16(const uint8_t *p)
{
	return ((uint16_t)p[0] | ((uint16_t)p[1] << CHAR_BIT));
}

/* The manufacturer name of an EDID, or an empty string when the bytes hold
 * no three letters. */
static void
edid_manufacturer(const uint8_t *buf, char *out)
{
	char letters[EDID_MANUFACTURER_LETTERS + 1];
	uint16_t code;
	unsigned i;

	out[0] = '\0';
	code = (uint16_t)((buf[EDID_MANUFACTURER_OFFSET] << CHAR_BIT) |
	    buf[EDID_MANUFACTURER_OFFSET + 1]);
	for (i = 0; i < EDID_MANUFACTURER_LETTERS; i++) {
		unsigned shift = (EDID_MANUFACTURER_LETTERS - 1 - i) *
		    EDID_MANUFACTURER_BITS;
		char c = (char)(((code >> shift) & EDID_MANUFACTURER_MASK) + '@');

		if (c < EDID_MANUFACTURER_LETTER_MIN ||
		    c > EDID_MANUFACTURER_LETTER_MAX)
			return;
		letters[i] = c;
	}
	letters[i] = '\0';
	memcpy(out, letters, sizeof(letters));
}

/* The product name of an EDID: the descriptor that names the monitor.  An
 * EDID with no such descriptor keeps an empty name. */
static void
edid_product_name(const uint8_t *buf, char *out, size_t len)
{
	unsigned i, j;

	out[0] = '\0';
	for (i = 0; i < EDID_DESCRIPTOR_COUNT; i++) {
		const uint8_t *d = buf + EDID_DESCRIPTOR_OFFSET +
		    i * EDID_DESCRIPTOR_SIZE;

		if (memcmp(d, "\0\0\0", EDID_DESCRIPTOR_TAG_OFFSET) != 0 ||
		    d[EDID_DESCRIPTOR_TAG_OFFSET] != EDID_TAG_MONITOR_NAME)
			continue;
		for (j = 0; j < EDID_NAME_LENGTH && j + 1 < len; j++) {
			uint8_t c = d[EDID_NAME_OFFSET + j];

			if (c == '\0' || c == '\n')
				break;
			out[j] = nvkms_printable_byte(c);
		}
		/* The name is padded with spaces in the EDID: they are not
		 * part of the name. */
		while (j > 0 && out[j - 1] == ' ')
			j--;
		out[j] = '\0';
		return;
	}
}

void
nvkms_edid_parse(nvkms_edid *edid)
{
	const uint8_t *buf = edid->buffer;
	unsigned size = edid->size;

	edid->manufacturer[0] = '\0';
	edid->product[0] = '\0';
	edid->product_id = 0;
	edid->serial = 0;
	edid->year = 0;
	edid->week = 0;
	/* All four descriptors must lie inside a complete valid base block. */
	if (!edid->valid || size < NVKMS_EDID_BASE_BLOCK_SIZE)
		return;
	edid_manufacturer(buf, edid->manufacturer);
	edid->product_id = edid_le16(buf + EDID_PRODUCT_ID_OFFSET);
	edid->serial = edid_le16(buf + EDID_SERIAL_OFFSET) |
	    ((uint32_t)edid_le16(buf + EDID_SERIAL_OFFSET + EDID_SERIAL_WORD_BYTES) <<
	    EDID_SERIAL_WORD_BITS);
	edid->week = buf[EDID_WEEK_OFFSET];
	edid->year = (unsigned)buf[EDID_YEAR_OFFSET] + EDID_YEAR_EPOCH;
	edid_product_name(buf, edid->product, sizeof(edid->product));
}
