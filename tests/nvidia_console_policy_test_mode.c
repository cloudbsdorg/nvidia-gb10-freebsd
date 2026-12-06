/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

struct choice_modes {
	const struct ncp_mode *modes;
	unsigned int n;
};

struct choice_firmware {
	int w, h, is_fw_gpu;
};

struct choice_expect {
	int error;
	unsigned int index;
	const char *why;
};

static void
check_choice(const char *name, enum ncp_mode_kind kind, uint32_t w,
    uint32_t h, const struct choice_modes *set,
    const struct choice_firmware *fw, const struct choice_expect *expect)
{
	struct ncp_mode_req req;
	const char *why;
	unsigned int index;
	int error;

	req.kind = kind;
	req.w = w;
	req.h = h;
	index = UINT_MAX;
	why = NULL;
	error = ncp_choose_mode(&req, set->modes, set->n, fw->w, fw->h,
	    fw->is_fw_gpu, &index, &why);
	CHECK(error == expect->error, name);
	if (error != 0)
		return;
	CHECK(index == expect->index, name);
	CHECK(why != NULL && strcmp(why, expect->why) == 0, name);
}

void
test_parse_enable(void)
{
	static const char *const refused[] = {
		"", "0", "1", "ON", "Off", "yes", "true", " on", "on ", "onn", "offx",
		"offline", "on\n"
	};
	unsigned int before, i;
	enum ncp_enable state;

	before = failures;
	state = NCP_ENABLE_ON;
	CHECK(ncp_parse_enable("off", &state) == 0 && state == NCP_ENABLE_OFF,
	    "off turns the provider off");
	CHECK(ncp_parse_enable("on", &state) == 0 && state == NCP_ENABLE_ON,
	    "on turns the provider on");
	/* Time: O(refused words). Space: O(1). */
	for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
		state = NCP_ENABLE_OFF;
		CHECK(ncp_parse_enable(refused[i], &state) == EINVAL &&
		    state == NCP_ENABLE_OFF, "only the words off and on parse");
	}
	CHECK(ncp_parse_enable(NULL, &state) == EINVAL &&
	    ncp_parse_enable("on", NULL) == EINVAL, "null arguments are refused");
	CHECK(NCP_ENABLE_TEXT_SIZE > sizeof("offline"),
	    "the tunable buffer holds a longer word than any accepted one");
	CHECK(strcmp(NCP_ENABLE_VALUES, "off on") == 0,
	    "the accepted words are listed as off on");
	group_ok(before, "enable accepts only the words off and on");
}

void
test_parse_mode(void)
{
	unsigned int before;
	unsigned int i;
	struct ncp_mode_req req;
	static const struct {
		const char *text;
		enum ncp_mode_kind kind;
		uint32_t w, h;
	} good[] = {
		{ "auto", NCP_MODE_AUTO, 0, 0 },
		{ "native", NCP_MODE_NATIVE, 0, 0 },
		{ "firmware", NCP_MODE_FIRMWARE, 0, 0 },
		{ "1x1", NCP_MODE_REQUESTED, 1, 1 },
		{ "1920x1080", NCP_MODE_REQUESTED, 1920, 1080 },
		{ "16384x16384", NCP_MODE_REQUESTED, 16384, 16384 },
		{ "001x0002", NCP_MODE_REQUESTED, 1, 2 }
	};
	static const char *const bad[] = {
		"", "AUTO", "1920", "x1080", "1920x", "0x1080",
		"1920x0", "16385x1", "1x16385", "1920X1080",
		" 1920x1080", "1920x1080 ", "+1x1", "1x+1", "1.0x2",
		"999999999999999999999x1", "1x2x3"
	};

	before = failures;
	/* Time: O(number of parse cases). Space: O(1). */
	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
		memset(&req, 0xff, sizeof(req));
		CHECK(ncp_parse_mode(good[i].text, &req) == 0, good[i].text);
		CHECK(req.kind == good[i].kind && req.w == good[i].w &&
		    req.h == good[i].h, good[i].text);
	}
	/* Time: O(number of invalid parse cases). Space: O(1). */
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		CHECK(ncp_parse_mode(bad[i], &req) == EINVAL, bad[i]);
	CHECK(ncp_parse_mode(NULL, &req) == EINVAL, "NULL mode text");
	CHECK(ncp_parse_mode("auto", NULL) == EINVAL, "NULL mode request");
	group_ok(before, "mode parsing");
}

void
test_choose_mode(void)
{
	unsigned int before;
	const struct ncp_mode firmware_modes[] = {
		{ 1280, 720, 60000, 1, 0 },
		{ 1920, 1080, 60000, 1, 0 },
		{ 1920, 1080, 75000, 1, 0 },
		{ 2560, 1440, 60000, 1, 1 }
	};
	const struct ncp_mode capped[] = {
		{ 1920, 1080, 60000, 1, 0 },
		{ 3840, 2160, 60000, 1, 0 },
		{ 4096, 2160, 144000, 1, 0 }
	};
	const struct ncp_mode large[] = {
		{ 4096, 2160, 60000, 1, 0 },
		{ 5120, 2880, 60000, 1, 0 }
	};
	const struct ncp_mode invalid[] = {
		{ 1920, 1080, 60000, 0, 1 },
		{ 3840, 2160, 60000, 0, 0 }
	};
	const struct ncp_mode requested[] = {
		{ 1280, 720, 60000, 1, 0 },
		{ 1280, 720, 144000, 1, 0 },
		{ 1920, 1080, 60000, 1, 1 }
	};

	before = failures;
	check_choice("auto keeps firmware at highest refresh", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){1920, 1080, 1},
	    &(struct choice_expect){0, 2, "firmware"});
	check_choice("auto ignores firmware size on another GPU", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){1920, 1080, 0},
	    &(struct choice_expect){0, 3, "preferred"});
	check_choice("auto falls back when firmware size is absent", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){800, 600, 1},
	    &(struct choice_expect){0, 3, "preferred"});
	check_choice("native selects preferred", NCP_MODE_NATIVE, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){1920, 1080, 1},
	    &(struct choice_expect){0, 3, "preferred"});
	check_choice("firmware selects highest refresh", NCP_MODE_FIRMWARE, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){1920, 1080, 1},
	    &(struct choice_expect){0, 2, "firmware"});
	check_choice("firmware requires its size", NCP_MODE_FIRMWARE, 0, 0,
	    &(struct choice_modes){firmware_modes, 4},
	    &(struct choice_firmware){800, 600, 1},
	    &(struct choice_expect){ENOENT, 0, NULL});
	check_choice("requested selects highest refresh", NCP_MODE_REQUESTED, 1280, 720,
	    &(struct choice_modes){requested, 3},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){0, 1, "requested"});
	check_choice("requested falls back to auto", NCP_MODE_REQUESTED, 640, 480,
	    &(struct choice_modes){requested, 3},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){0, 2, "preferred"});
	check_choice("largest is capped at 3840x2160", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){capped, 3},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){0, 1, "largest"});
	check_choice("largest is uncapped when no capped mode exists", NCP_MODE_NATIVE, 0, 0,
	    &(struct choice_modes){large, 2},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){0, 1, "largest"});
	check_choice("native without preferred selects largest", NCP_MODE_NATIVE, 0, 0,
	    &(struct choice_modes){capped, 3},
	    &(struct choice_firmware){1920, 1080, 1},
	    &(struct choice_expect){0, 1, "largest"});
	check_choice("no valid mode", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){invalid, 2},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){ENOENT, 0, NULL});
	check_choice("empty mode list", NCP_MODE_AUTO, 0, 0,
	    &(struct choice_modes){NULL, 0},
	    &(struct choice_firmware){0, 0, 0},
	    &(struct choice_expect){ENOENT, 0, NULL});
	CHECK(ncp_choose_mode(NULL, requested, 3, 0, 0, 0, &(unsigned int){ 0 },
	    NULL) == EINVAL, "NULL choose request");
	group_ok(before, "mode selection");
}
