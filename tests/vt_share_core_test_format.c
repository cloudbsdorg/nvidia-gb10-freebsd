/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

static void
round_trip(const struct vsc_config *want)
{
	struct vsc_config got;
	char text[VSC_MAX_OUTPUTS * VSC_ID_MAX];

	vsc_config_default(&got);
	CHECK(vsc_format_mode(want, text, sizeof(text)) == 0, "format mode");
	CHECK(vsc_parse_mode(&got, text) == 0 && got.mode == want->mode,
	    "mode parse(format) round trip");
	CHECK(vsc_format_outputs(want, text, sizeof(text)) == 0,
	    "format outputs");
	CHECK(vsc_parse_outputs(&got, text) == 0 &&
	    got.noutputs == want->noutputs &&
	    memcmp(got.outputs, want->outputs, sizeof(got.outputs)) == 0,
	    "outputs parse(format) round trip");
	CHECK(vsc_format_primary(want, text, sizeof(text)) == 0,
	    "format primary");
	CHECK(vsc_parse_primary(&got, text) == 0 &&
	    strcmp(got.primary, want->primary) == 0,
	    "primary parse(format) round trip");
	CHECK(vsc_format_scale(want, text, sizeof(text)) == 0, "format scale");
	CHECK(vsc_parse_scale(&got, text) == 0 && got.scale == want->scale,
	    "scale parse(format) round trip");
	CHECK(vsc_format_canvas(want, text, sizeof(text)) == 0, "format canvas");
	CHECK(vsc_parse_canvas(&got, text) == 0 &&
	    got.canvas.kind == want->canvas.kind && got.canvas.w == want->canvas.w &&
	    got.canvas.h == want->canvas.h, "canvas parse(format) round trip");
}

void
test_formatters(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	char text[VSC_MAX_OUTPUTS * VSC_ID_MAX];
	char tiny[1];

	vsc_config_default(&cfg);
	round_trip(&cfg);
	CHECK(vsc_parse_mode(&cfg, "list") == 0, "list for formatting");
	CHECK(vsc_parse_outputs(&cfg, "pci13:1:0:0/DP-1,efi/efifb") == 0,
	    "outputs for formatting");
	CHECK(vsc_parse_primary(&cfg, "pci13:1:0:0/DP-1") == 0,
	    "primary for formatting");
	CHECK(vsc_parse_scale(&cfg, "4") == 0, "scale for formatting");
	CHECK(vsc_parse_canvas(&cfg, "1920x1080") == 0, "canvas for formatting");
	round_trip(&cfg);
	CHECK(vsc_format_outputs(&cfg, text, sizeof(text)) == 0 &&
	    strcmp(text, "pci13:1:0:0/DP-1,efi/efifb") == 0,
	    "canonical formatted list");
	CHECK(vsc_format_mode(&cfg, tiny, sizeof(tiny)) == EINVAL,
	    "short mode buffer");
	CHECK(vsc_format_outputs(&cfg, tiny, sizeof(tiny)) == EINVAL,
	    "short outputs buffer");
	CHECK(vsc_format_primary(&cfg, tiny, sizeof(tiny)) == EINVAL,
	    "short primary buffer");
	CHECK(vsc_format_scale(&cfg, tiny, sizeof(tiny)) == EINVAL,
	    "short scale buffer");
	CHECK(vsc_format_canvas(&cfg, tiny, sizeof(tiny)) == EINVAL,
	    "short canvas buffer");
	cfg.primary[0] = '\0';
	CHECK(vsc_format_primary(&cfg, text, sizeof(text)) == 0 &&
	    strcmp(text, "firmware") == 0, "empty primary formats as firmware");
	group_ok(before, "configuration formatters and round trips");
}
