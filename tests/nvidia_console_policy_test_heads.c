/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

static void
oracle_assign_heads(const uint32_t *masks, unsigned int ndisplays,
    unsigned int nheads, int *assigned)
{
	int used[32];
	unsigned int display, head;

	memset(used, 0, sizeof(used));
	/* Time: O(ndisplays * nheads). Space: O(nheads), fixed at 32. */
	for (display = 0; display < ndisplays; display++) {
		assigned[display] = -1;
		for (head = 0; head < nheads; head++) {
			if (!used[head] &&
			    (masks[display] & ((uint32_t)1 << head)) != 0) {
				assigned[display] = (int)head;
				used[head] = 1;
				break;
			}
		}
	}
}

void
test_assign_heads(void)
{
	unsigned int before;
	unsigned int encoded, expected_index;
	uint32_t masks[3];
	int actual[3], expected[3];
	const uint32_t competing[] = { 1, 1 };
	const uint32_t high[] = { 0x80000000U, 0x80000001U };
	const uint32_t shared[] = { 0x6, 0x6, 0x4 };
	int out[3];

	before = failures;
	memset(out, 0, sizeof(out));
	CHECK(ncp_assign_heads(competing, 2, 4, out) == 0,
	    "competing heads return success");
	CHECK(out[0] == 0 && out[1] == -1, "two displays compete for one head");
	CHECK(ncp_assign_heads(high, 2, 32, out) == 0, "high masks succeed");
	CHECK(out[0] == 31 && out[1] == 0, "high-only mask and lowest free bit");
	CHECK(ncp_assign_heads(shared, 3, 4, out) == 0, "shared masks succeed");
	CHECK(out[0] == 1 && out[1] == 2 && out[2] == -1,
	    "greedy assignment in display order");
	CHECK(ncp_assign_heads(shared, 3, 0, out) == 0, "zero heads succeeds");
	CHECK(out[0] == -1 && out[1] == -1 && out[2] == -1,
	    "zero heads produces unassigned displays");
	CHECK(ncp_assign_heads(shared, 3, 33, out) == EINVAL,
	    "more than 32 heads is invalid");
	CHECK(ncp_assign_heads(NULL, 1, 4, out) == EINVAL, "NULL masks");
	CHECK(ncp_assign_heads(shared, 3, 4, NULL) == EINVAL, "NULL output");

	/* Time: O(3 * 4 * mask combinations). Space: O(1), fixed arrays. */
	for (encoded = 0; encoded < 64; encoded++) {
		masks[0] = encoded & 0xf;
		masks[1] = (encoded >> 4) & 0xf;
		masks[2] = 0xf;
		if (encoded >= 16)
			masks[2] = (encoded >> 2) & 0xf;
		oracle_assign_heads(masks, 3, 4, expected);
		CHECK(ncp_assign_heads(masks, 3, 4, actual) == 0,
		    "oracle case succeeds");
		for (expected_index = 0; expected_index < 3; expected_index++)
			CHECK(actual[expected_index] == expected[expected_index],
			    "independent head-assignment oracle");
	}
	group_ok(before, "head assignment and independent oracle");
}

void
test_connector_name(void)
{
	unsigned int before;
	unsigned int i;
	char buf[64];
	char type[40];
	char expected[40];

	before = failures;
	CHECK(ncp_connector_name(buf, sizeof(buf), "DP", 1, "") == 0,
	    "plain connector");
	CHECK(strcmp(buf, "DP-1") == 0, "plain connector text");
	CHECK(ncp_connector_name(buf, sizeof(buf), "DP", 1, "1.2") == 0,
	    "MST connector");
	CHECK(strcmp(buf, "DP-1-1.2") == 0, "MST connector text");
	CHECK(ncp_connector_name(buf, sizeof(buf), "DVI I", 2, NULL) == 0,
	    "sanitized connector");
	CHECK(strcmp(buf, "DVI_I-2") == 0, "sanitized connector text");
	CHECK(ncp_connector_name(buf, sizeof(buf), "USB/C", 12, "1/2:3") == 0,
	    "all connector fields are sanitized");
	CHECK(strcmp(buf, "USB_C-12-1_2_3") == 0, "sanitized MST text");

	memset(type, 'A', sizeof(type));
	type[29] = '\0';
	CHECK(ncp_connector_name(buf, 32, type, 1, NULL) == 0,
	    "31-character connector fits");
	CHECK(strlen(buf) == 31, "31-character connector length");
	type[29] = 'A';
	type[30] = '\0';
	CHECK(ncp_connector_name(buf, sizeof(buf), type, 1, NULL) == EINVAL,
	    "32-character connector fails");
	CHECK(buf[0] == '\0', "failed 32-character name clears the buffer");
	CHECK(ncp_connector_name(buf, 4, "DP", 1, NULL) == EINVAL,
	    "short output buffer fails");
	CHECK(ncp_connector_name(NULL, 0, "DP", 1, NULL) == EINVAL,
	    "NULL connector buffer");
	CHECK(ncp_connector_name(buf, sizeof(buf), NULL, 1, NULL) == EINVAL,
	    "NULL connector type");
	CHECK(ncp_connector_name(buf, sizeof(buf), "", 1, NULL) == EINVAL,
	    "empty connector type");

	/* Time: O(31-character boundary cases). Space: O(1), fixed arrays. */
	for (i = 0; i < 29; i++)
		expected[i] = 'A';
	expected[29] = '-';
	expected[30] = '1';
	expected[31] = '\0';
	type[29] = '\0';
	CHECK(ncp_connector_name(buf, sizeof(buf), type, 1, NULL) == 0,
	    "boundary name remains usable");
	CHECK(strcmp(buf, expected) == 0, "31-character boundary text");
	group_ok(before, "connector naming and sanitization");
}

void
test_pitch(void)
{
	unsigned int before;

	before = failures;
	CHECK(ncp_pitch(640, 4, 0) == 2560, "default alignment");
	CHECK(ncp_pitch(641, 4, 256) == 2816, "round pitch up");
	CHECK(ncp_pitch(641, 4, 1) == 2564, "byte alignment");
	CHECK(ncp_pitch(0, 4, 256) == 0, "zero width");
	CHECK(ncp_pitch(641, 4, 3) == 0, "non-power-of-two alignment");
	CHECK(ncp_pitch(UINT32_MAX, 4, 256) == 0, "multiplication overflow");
	CHECK(ncp_pitch(1073741823U, 4, 256) == 0, "rounding overflow");
	CHECK(ncp_pitch(1073741823U, 4, 1) == 4294967292U,
	    "largest non-overflowing pitch");
	group_ok(before, "pitch arithmetic and overflow");
}

void
test_version_macros(void)
{
	unsigned int before = failures;
	uint32_t major, minor, patch;

	CHECK(vsc_version_parse(NCP_VERSION_STRING, &major, &minor, &patch) == 0,
	    "the provider version string parses");
	CHECK(major == NCP_VERSION_MAJOR && minor == NCP_VERSION_MINOR &&
	    patch == NCP_VERSION_PATCH, "version string and integers agree");
	group_ok(before, "provider version macros agree");
}

void
test_rescan_policy(void)
{
	unsigned int before = failures;

	CHECK(ncp_rescan_plan(1, 1, 1) == NCP_RESCAN_DEFER,
	    "rescan while yielded is deferred");
	CHECK(ncp_rescan_plan(1, 1, 0) == NCP_RESCAN_RESTART,
	    "live rescan stops and starts the GPU");
	CHECK(ncp_rescan_plan(0, 1, 0) == NCP_RESCAN_RETRY,
	    "known PCI device retries a missing NVKMS device");
	CHECK(ncp_rescan_plan(0, 1, 1) == NCP_RESCAN_RETRY,
	    "missing device retry does not depend on stale yield state");
	CHECK(ncp_rescan_plan(0, 0, 0) == NCP_RESCAN_NONE,
	    "unknown PCI device has nothing to retry");
	group_ok(before, "display rescan policy");
}
