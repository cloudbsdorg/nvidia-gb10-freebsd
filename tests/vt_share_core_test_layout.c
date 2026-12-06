/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

/*
 * One layout case per line:
 *   name | w0 h0 | w1 h1 | scale | canvas | primary | live cw ch |
 *   scale0 offx0 offy0 | scale1 offx1 offy1
 * "-" leaves the setting at its default.  The expected numbers come from
 * the rules (canvas = smallest live output unless told, scale = integer
 * fit, offsets centre the scaled canvas), worked by hand.
 */
static const char layout_cases[] =
    "exact fit | 1920 1080 | 3840 2160 | - | - | - | 2 1920 1080 | 1 0 0 | 2 0 0\n"
    "centred larger output | 2560 1440 | 1920 1080 | - | - | - | 2 1920 1080 | 1 320 180 | 1 0 0\n"
    "fixed scale three | 640 360 | 1920 1080 | 3 | - | - | 2 640 360 | 3 -640 -360 | 3 0 0\n"
    "primary canvas | 640 360 | 1920 1080 | - | primary | pci0:0:0:0/b | 2 1920 1080 | 1 -640 -360 | 1 0 0\n"
    "fixed canvas | 640 360 | 1920 1080 | - | 800x600 | - | 2 800 600 | 1 -80 -120 | 1 560 240\n"
    "capped automatic canvas | 8192 4800 | 8192 4800 | - | - | - | 2 4096 2400 | 2 0 0 | 2 0 0\n";

static void
run_layout_case(const char *line)
{
	char name[64], scale[16], canvas[16], primary[VSC_ID_MAX], message[128];
	struct vsc_config cfg;
	struct vsc_output outs[2];
	unsigned int w0, h0, w1, h1, live, ecw, ech;
	int s0, x0, y0, s1, x1, y1;
	uint32_t cw, ch;

	CHECK(sscanf(line, " %63[^|]| %u %u | %u %u | %15s | %15s | %63s | "
	    "%u %u %u | %d %d %d | %d %d %d", name, &w0, &h0, &w1, &h1, scale,
	    canvas, primary, &live, &ecw, &ech, &s0, &x0, &y0, &s1, &x1, &y1) ==
	    17, "layout case line parses");
	vsc_config_default(&cfg);
	if (strcmp(scale, "-") != 0)
		CHECK(vsc_parse_scale(&cfg, scale) == 0, "case scale parses");
	if (strcmp(canvas, "-") != 0)
		CHECK(vsc_parse_canvas(&cfg, canvas) == 0, "case canvas parses");
	if (strcmp(primary, "-") != 0)
		CHECK(vsc_parse_primary(&cfg, primary) == 0, "case primary parses");
	outs[0] = make_output("pci0:0:0:0/a");
	outs[0].width = w0;
	outs[0].height = h0;
	outs[1] = make_output("pci0:0:0:0/b");
	outs[1].width = w1;
	outs[1].height = h1;
	snprintf(message, sizeof(message), "%s: both outputs selected", name);
	CHECK(vsc_select(&cfg, outs, 2) == 2, message);
	snprintf(message, sizeof(message), "%s: live output count", name);
	CHECK((unsigned int)vsc_layout(&cfg, outs, 2, &cw, &ch,
	    VSC_CANVAS_MAX_WIDTH, VSC_CANVAS_MAX_HEIGHT) == live, message);
	snprintf(message, sizeof(message), "%s: canvas size", name);
	CHECK(cw == ecw && ch == ech, message);
	snprintf(message, sizeof(message), "%s: scale and offset of output a", name);
	CHECK((int)outs[0].scale == s0 && outs[0].off_x == x0 &&
	    outs[0].off_y == y0, message);
	snprintf(message, sizeof(message), "%s: scale and offset of output b", name);
	CHECK((int)outs[1].scale == s1 && outs[1].off_x == x1 &&
	    outs[1].off_y == y1, message);
}

static void
test_layout_cases(void)
{
	const char *line, *end;
	char buffer[256];
	size_t length;

	/* Time: O(number of cases). Space: O(1). */
	for (line = layout_cases; *line != '\0'; line = end + 1) {
		end = strchr(line, '\n');
		length = (size_t)(end - line);
		CHECK(length < sizeof(buffer), "layout case line fits");
		memcpy(buffer, line, length);
		buffer[length] = '\0';
		run_layout_case(buffer);
	}
}

static void
test_layout_limits(void)
{
	struct vsc_config cfg;
	struct vsc_output outs[2];
	uint32_t cw, ch;

	vsc_config_default(&cfg);
	outs[0] = make_output("pci0:0:0:0/a");
	outs[1] = make_output("pci0:0:0:0/b");
	CHECK(vsc_select(&cfg, outs, 2) == 2, "limits selection");
	cfg.canvas.kind = VSC_CANVAS_FIXED;
	cfg.canvas.w = 0;
	cfg.canvas.h = 20000;
	CHECK(vsc_layout(&cfg, outs, 2, &cw, &ch, VSC_CANVAS_MAX_WIDTH,
	    VSC_CANVAS_MAX_HEIGHT) == 2 && cw == 1 && ch == VSC_CANVAS_MAX_HEIGHT,
	    "fixed canvas clamped at both limits");
	vsc_config_default(&cfg);
	outs[0].failed = 1;
	outs[1].failed = 1;
	CHECK(vsc_select(&cfg, outs, 2) == 0, "no live selection");
	cw = ch = 99;
	CHECK(vsc_layout(&cfg, outs, 2, &cw, &ch, VSC_CANVAS_MAX_WIDTH,
	    VSC_CANVAS_MAX_HEIGHT) == 0 && cw == 0 && ch == 0,
	    "no live output has a zero canvas");
	CHECK(vsc_layout(&cfg, outs, 2, &cw, &ch, 0, VSC_CANVAS_MAX_HEIGHT) == 0,
	    "a zero width limit lays nothing out");
}

void
test_layout(void)
{
	unsigned int before = failures;

	test_layout_cases();
	test_layout_limits();
	group_ok(before, "canvas layout, scaling and offsets");
}
