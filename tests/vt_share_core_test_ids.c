/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

void
test_version(void)
{
	unsigned int before = failures;
	static const struct {
		const char *text;
		uint32_t major, minor, patch;
	} good[] = {
		{"0.0.0", 0, 0, 0},
		{"1.2.3", 1, 2, 3},
		{"65535.65535.65535", 65535, 65535, 65535},
		{"01.002.0003", 1, 2, 3}
	};
	static const char *const bad[] = {
		"", "1", "1.2", "1.2.3.4", "1..2", "a.2.3",
		"1.+2.3", "65536.0.0", "0.65536.0", "0.0.65536",
		" 1.2.3", "1.2.3 ", "1.2.3\n", "-1.2.3", "1.2.03x"
	};
	uint32_t major, minor, patch;
	size_t i;

	CHECK(VSC_MAX_OUTPUTS == 32, "output limit");
	CHECK(VSC_ID_MAX == 64, "id storage limit");
	CHECK(VSC_LIST_MAX == 1024, "list storage limit");
	CHECK(VSC_CANVAS_MAX_WIDTH == 4096, "canvas width cap");
	CHECK(VSC_CANVAS_MAX_HEIGHT == 2400, "canvas height cap");
	CHECK(VT_SHARE_VERSION_MAJOR == 1, "major version constant");
	CHECK(VT_SHARE_VERSION_MINOR == 0, "minor version constant");
	CHECK(VT_SHARE_VERSION_PATCH == 0, "patch version constant");
	CHECK(strcmp(VT_SHARE_VERSION_STRING, "1.0.0") == 0, "version string");
	CHECK(VT_SHARE_ABI_VERSION == 1, "ABI constant");
	/* Time: O(number of valid version cases). Space: O(1). */
	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
		major = minor = patch = 99;
		CHECK(vsc_version_parse(good[i].text, &major, &minor, &patch) == 0,
		    good[i].text);
		CHECK(major == good[i].major && minor == good[i].minor &&
		    patch == good[i].patch, "parsed version components");
	}
	/* Time: O(number of invalid version cases). Space: O(1). */
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		CHECK(vsc_version_parse(bad[i], &major, &minor, &patch) == EINVAL,
		    bad[i]);
	CHECK(vsc_version_parse(NULL, &major, &minor, &patch) == EINVAL,
	    "NULL version");
	CHECK(vsc_version_parse(VT_SHARE_VERSION_STRING, &major, &minor,
	    &patch) == 0, "parse exported version string");
	CHECK(major == VT_SHARE_VERSION_MAJOR && minor == VT_SHARE_VERSION_MINOR &&
	    patch == VT_SHARE_VERSION_PATCH, "version string and integers agree");
	group_ok(before, "version and limits");
}

void
test_ids(void)
{
	unsigned int before = failures;
	static const char *const valid[] = {
		"efi/efifb",
		"pci0:0:0:0/a",
		"pci13:1:0:0/DP-1",
		"pci13:255:31:7/HDMI-0",
		"pci65535:10:2:3/DP-1-1.2",
		"pci1:2:3:4/ABCDEFGHIJKLMNOPQRSTUVWXYZ12345",
		"pci1:2:3:4/abcdefghijklmnopqrstuvwxyz12345",
		"pci1:2:3:4/a.b_c-d",
		"pci9:8:7:6/0",
		"pci10:20:30:6/e.f",
		"pci1:0:0:0/efifb",
		"pci1:2:3:4/UPPER.lower-0_9"
	};
	static const char *const invalid[] = {
		"0",
		"card0",
		"nvidia0",
		"pci13:1:0:0",
		"pci13:1:0:0/",
		"pci13:01:0:0/DP-1",
		"pci13:256:0:0/DP-1",
		"pci13:1:32:0/DP-1",
		"pci13:1:0:8/DP-1",
		"PCI13:1:0:0/DP-1",
		"pci13:1:0:0/DP 1",
		"pci13:1:0:0/DP/1",
		"efi/EFIFB",
		"pci13:-1:0:0/DP-1",
		"pci13:1:00:0/DP-1"
	};
	char long_id[65];
	char long_connector[64];
	size_t i;

	CHECK(sizeof(valid) / sizeof(valid[0]) == 12, "12 valid id rows");
	CHECK(sizeof(invalid) / sizeof(invalid[0]) == 15, "15 invalid id rows");
	/* Time: O(number of valid ids * id length). Space: O(1). */
	for (i = 0; i < sizeof(valid) / sizeof(valid[0]); i++)
		CHECK(vsc_id_valid(valid[i]) == 1, valid[i]);
	/* Time: O(number of invalid ids * id length). Space: O(1). */
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
		CHECK(vsc_id_valid(invalid[i]) == 0, invalid[i]);
	CHECK(vsc_id_valid("") == 0, "empty id");
	CHECK(vsc_id_valid(NULL) == 0, "NULL id");
	CHECK(vsc_id_valid("pci01:1:0:0/DP-1") == 0, "leading zero domain");
	CHECK(vsc_id_valid("pci13:1:0:0/DP+1") == 0, "bad connector byte");
	memset(long_id, 'a', 64);
	long_id[64] = '\0';
	CHECK(vsc_id_valid(long_id) == 0, "id of 64 characters");
	memset(long_id, 0, sizeof(long_id));
	memcpy(long_id, "pci13:1:0:0/", 12);
	memset(long_id + 12, 'x', 52);
	CHECK(strlen(long_id) == 64 && vsc_id_valid(long_id) == 0,
	    "64-character PCI id");
	memset(long_connector, 0, sizeof(long_connector));
	memcpy(long_connector, "pci13:1:0:0/", 12);
	memset(long_connector + 12, 'c', 32);
	CHECK(vsc_id_valid(long_connector) == 0, "32-character connector");
	group_ok(before, "stable id validation");
}

void
test_connector_and_decimal(void)
{
	unsigned int before = failures;
	char name[VSC_CONNECTOR_LENGTH_MAX + 2];
	const char *text = "12345";
	const char *mixed = "1x";
	uint32_t value;

	CHECK(vsc_connector_name_valid("DP-1") == 1, "plain connector name");
	CHECK(vsc_connector_name_valid("") == 0, "empty connector name");
	CHECK(vsc_connector_name_valid(NULL) == 0, "NULL connector name");
	CHECK(vsc_connector_name_valid("DP 1") == 0, "space in connector name");
	memset(name, 'c', VSC_CONNECTOR_LENGTH_MAX);
	name[VSC_CONNECTOR_LENGTH_MAX] = '\0';
	CHECK(vsc_connector_name_valid(name) == 1, "longest connector name");
	name[VSC_CONNECTOR_LENGTH_MAX] = 'c';
	name[VSC_CONNECTOR_LENGTH_MAX + 1] = '\0';
	CHECK(vsc_connector_name_valid(name) == 0, "connector name one too long");
	CHECK(vsc_connector_char('a') && vsc_connector_char('Z') &&
	    vsc_connector_char('7') && vsc_connector_char('.') &&
	    vsc_connector_char('_') && vsc_connector_char('-'),
	    "connector characters");
	CHECK(!vsc_connector_char(' ') && !vsc_connector_char('/') &&
	    !vsc_connector_char('+'), "refused connector characters");
	CHECK(vsc_decimal(text, text + 5, 99999, &value) == 0 && value == 12345,
	    "decimal at the limit");
	CHECK(vsc_decimal(text, text + 5, 12344, &value) == EINVAL,
	    "decimal one over the limit");
	CHECK(vsc_decimal(text, text, 99, &value) == EINVAL, "empty decimal");
	CHECK(vsc_decimal(mixed, mixed + 2, 99, &value) == EINVAL,
	    "non-digit in a decimal");
	group_ok(before, "connector names and decimals");
}
