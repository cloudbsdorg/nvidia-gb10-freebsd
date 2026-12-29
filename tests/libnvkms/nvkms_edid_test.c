/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <string.h>

#include <nvkms/nvkms_json.h>

#include "nvkms_backend.h"

enum {
	EDID_TEST_BLOCK_SIZE = 128,
	EDID_TEST_PARTIAL_SIZE = 62,
	EDID_TEST_TAG_OFFSET = 57,
	EDID_TEST_NAME_OFFSET = 59,
	EDID_TEST_NAME_TAG = 0xfc,
	EDID_TEST_ESCAPE = 0x1b,
	EDID_TEST_NON_ASCII = 0xff,
};

/* The descriptor crosses the reported end in the partial reply. */
static const nvkms_edid hostile = {
	.size = EDID_TEST_BLOCK_SIZE,
	.present = 1,
	.valid = 1,
	.buffer = {
		0, 255, 255, 255, 255, 255, 255, 0, 0x10, 0xac,
		[EDID_TEST_TAG_OFFSET] = EDID_TEST_NAME_TAG,
		[EDID_TEST_NAME_OFFSET] = 'A', EDID_TEST_ESCAPE, EDID_TEST_NON_ASCII,
		'B',
	},
};

int
main(int argc, char **argv)
{
	nvkms_edid edid = hostile;
	unsigned failures = 0;

	(void)argv;
	if (argc > 1) {
		nvkms_json_error(stdout, NVKMS_E_IO, "\x80\xff");
		return (0);
	}

	edid.size = EDID_TEST_PARTIAL_SIZE;
	nvkms_edid_parse(&edid);
	if (edid.product[0] != '\0') {
		puts("FAIL parsed EDID descriptor past the reported length");
		failures++;
	}
	edid = hostile;
	edid.valid = 0;
	nvkms_edid_parse(&edid);
	if (edid.product[0] != '\0' || edid.manufacturer[0] != '\0') {
		puts("FAIL decoded an EDID marked invalid");
		failures++;
	}
	edid = hostile;
	nvkms_edid_parse(&edid);
	if (strcmp(edid.product, "A??B") != 0 ||
	    edid.buffer[EDID_TEST_NAME_OFFSET + 1] != EDID_TEST_ESCAPE) {
		puts("FAIL expected safe product text and unchanged EDID bytes");
		failures++;
	}
	if (failures == 0)
		puts("ok EDID bounds, validity, safe product and preserved raw bytes");
	return (failures != 0);
}
