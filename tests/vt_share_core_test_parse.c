/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

typedef int (*parse_fn)(struct vsc_config *cfg, const char *text);

/* A parser must refuse text with EINVAL and leave the configuration as it was. */
static void
check_bad(struct vsc_config *cfg, parse_fn parse, const char *what,
    const char *text)
{
	struct vsc_config before = *cfg;
	char message[160];

	snprintf(message, sizeof(message), "%s: \"%s\" is refused", what,
	    text != NULL ? text : "(null)");
	CHECK(parse(cfg, text) == EINVAL, message);
	snprintf(message, sizeof(message), "%s: \"%s\" leaves the config as it was",
	    what, text != NULL ? text : "(null)");
	CHECK(config_same(cfg, &before), message);
}

static void
test_parse_defaults_and_mode(struct vsc_config *cfg)
{
	static const char *const bad_modes[] = {
		"", "ALL", " primary", "list ", "other"
	};
	size_t i;

	vsc_config_default(cfg);
	CHECK(cfg->mode == VSC_MODE_ALL, "default mode");
	CHECK(cfg->noutputs == 0, "default outputs");
	CHECK(strcmp(cfg->primary, "firmware") == 0, "default primary");
	CHECK(cfg->scale == 0, "default automatic scale");
	CHECK(cfg->canvas.kind == VSC_CANVAS_AUTO && cfg->canvas.w == 0 &&
	    cfg->canvas.h == 0, "default automatic canvas");
	CHECK(vsc_parse_mode(cfg, "primary") == 0 && cfg->mode == VSC_MODE_PRIMARY,
	    "primary mode");
	CHECK(vsc_parse_mode(cfg, "list") == 0 && cfg->mode == VSC_MODE_LIST,
	    "list mode");
	CHECK(vsc_parse_mode(cfg, "all") == 0 && cfg->mode == VSC_MODE_ALL,
	    "all mode");
	/* Time: O(number of bad modes). Space: O(config size). */
	for (i = 0; i < sizeof(bad_modes) / sizeof(bad_modes[0]); i++)
		check_bad(cfg, vsc_parse_mode, "bad mode refused and config unchanged", bad_modes[i]);
	check_bad(cfg, vsc_parse_mode, "bad mode refused and config unchanged", NULL);
}

static void
test_parse_outputs(struct vsc_config *cfg)
{
	static const char *const bad_lists[] = {
		" ", ",", "efi/efifb,", ",efi/efifb", "efi/efifb,,efi/efifb",
		"card0", "efi/efifb, efi/efifb"
	};
	char many[VSC_LIST_MAX * 3];
	char item[32];
	size_t i, used;

	CHECK(vsc_parse_outputs(cfg, "") == 0 && cfg->noutputs == 0,
	    "empty output list");
	CHECK(vsc_parse_outputs(cfg, "pci13:1:0:0/DP-1") == 0 &&
	    cfg->noutputs == 1 && strcmp(cfg->outputs[0], "pci13:1:0:0/DP-1") == 0,
	    "one output");
	CHECK(vsc_parse_outputs(cfg,
	    "  pci13:1:0:0/DP-1 ,\tefi/efifb  ") == 0 && cfg->noutputs == 2 &&
	    strcmp(cfg->outputs[0], "pci13:1:0:0/DP-1") == 0 &&
	    strcmp(cfg->outputs[1], "efi/efifb") == 0, "trimmed output list");
	/* Time: O(number of bad output lists). Space: O(config size). */
	for (i = 0; i < sizeof(bad_lists) / sizeof(bad_lists[0]); i++)
		check_bad(cfg, vsc_parse_outputs, "bad outputs refused and config unchanged", bad_lists[i]);
	check_bad(cfg, vsc_parse_outputs, "bad outputs refused and config unchanged", NULL);

	used = 0;
	many[0] = '\0';
	/* Time: O(VSC_MAX_OUTPUTS). Space: O(list size). */
	for (i = 0; i < VSC_MAX_OUTPUTS; i++) {
		snprintf(item, sizeof(item), "%spci0:0:0:0/c%zu", i == 0 ? "" : ",",
		    i);
		memcpy(many + used, item, strlen(item) + 1);
		used += strlen(item);
	}
	CHECK(vsc_parse_outputs(cfg, many) == 0 && cfg->noutputs == VSC_MAX_OUTPUTS,
	    "exactly 32 outputs");
	memcpy(many + used, ",pci0:0:0:0/extra", 18);
	check_bad(cfg, vsc_parse_outputs, "bad outputs refused and config unchanged", many);
}

static void
test_parse_primary_and_scale(struct vsc_config *cfg)
{
	static const char *const bad_primaries[] = {
		"", "Firmware", "card0", " firmware"
	};
	static const char *const bad_scales[] = {
		"", "0", "5", "01", "AUTO", " 1", "1 "
	};
	char value[2];
	size_t i;

	CHECK(vsc_parse_primary(cfg, "firmware") == 0 &&
	    strcmp(cfg->primary, "firmware") == 0, "firmware primary");
	CHECK(vsc_parse_primary(cfg, "pci13:1:0:0/DP-1") == 0 &&
	    strcmp(cfg->primary, "pci13:1:0:0/DP-1") == 0, "explicit primary");
	/* Time: O(number of bad primary values). Space: O(config size). */
	for (i = 0; i < sizeof(bad_primaries) / sizeof(bad_primaries[0]); i++)
		check_bad(cfg, vsc_parse_primary, "bad primary refused and config unchanged", bad_primaries[i]);
	check_bad(cfg, vsc_parse_primary, "bad primary refused and config unchanged", NULL);

	CHECK(vsc_parse_scale(cfg, "auto") == 0 && cfg->scale == 0,
	    "automatic scale");
	/* Time: O(fixed scale range). Space: O(1). */
	for (i = 1; i <= VSC_SCALE_MAX; i++) {
		value[0] = (char)('0' + i);
		value[1] = '\0';
		CHECK(vsc_parse_scale(cfg, value) == 0 && cfg->scale == i,
		    "fixed scale");
	}
	/* Time: O(number of bad scale values). Space: O(config size). */
	for (i = 0; i < sizeof(bad_scales) / sizeof(bad_scales[0]); i++)
		check_bad(cfg, vsc_parse_scale, "bad scale refused and config unchanged", bad_scales[i]);
	check_bad(cfg, vsc_parse_scale, "bad scale refused and config unchanged", NULL);
}

static void
test_parse_canvas(struct vsc_config *cfg)
{
	static const char *const bad_canvases[] = {
		"", "0x1", "1x0", "4097x1", "1x2401", "16384x16384",
		"1920X1080", "1920", "1920x", "x1080", " 1920x1080",
		"1x2x3", "-1x2", "1.0x2"
	};
	size_t i;

	CHECK(vsc_parse_canvas(cfg, "auto") == 0 &&
	    cfg->canvas.kind == VSC_CANVAS_AUTO, "automatic canvas");
	CHECK(vsc_parse_canvas(cfg, "primary") == 0 &&
	    cfg->canvas.kind == VSC_CANVAS_PRIMARY, "primary canvas");
	CHECK(vsc_parse_canvas(cfg, "1920x1080") == 0 &&
	    cfg->canvas.kind == VSC_CANVAS_FIXED && cfg->canvas.w == 1920 &&
	    cfg->canvas.h == 1080, "fixed canvas");
	CHECK(vsc_parse_canvas(cfg, "1x1") == 0 && cfg->canvas.w == 1 &&
	    cfg->canvas.h == 1, "minimum fixed canvas");
	CHECK(vsc_parse_canvas(cfg, "4096x2400") == 0 &&
	    cfg->canvas.w == VSC_CANVAS_MAX_WIDTH &&
	    cfg->canvas.h == VSC_CANVAS_MAX_HEIGHT, "maximum fixed canvas");
	CHECK(vsc_parse_canvas(cfg, "0001x0002") == 0 && cfg->canvas.w == 1 &&
	    cfg->canvas.h == 2, "decimal fixed canvas");
	/* Time: O(number of bad canvas values). Space: O(config size). */
	for (i = 0; i < sizeof(bad_canvases) / sizeof(bad_canvases[0]); i++)
		check_bad(cfg, vsc_parse_canvas, "bad canvas refused and config unchanged", bad_canvases[i]);
	check_bad(cfg, vsc_parse_canvas, "bad canvas refused and config unchanged", NULL);
}

void
test_parsers(void)
{
	unsigned int before_group = failures;
	struct vsc_config cfg, old;

	test_parse_defaults_and_mode(&cfg);
	test_parse_outputs(&cfg);
	test_parse_primary_and_scale(&cfg);
	test_parse_canvas(&cfg);
	old = cfg;
	check_bad(&cfg, vsc_parse_outputs, "duplicate outputs refused and config unchanged",
	    "pci13:1:0:0/DP-1,pci13:1:0:0/DP-1");
	CHECK(config_same(&cfg, &old), "duplicate rejection is atomic");
	group_ok(before_group, "configuration parsers and atomic errors");
}

void
test_bad_output_item(void)
{
	unsigned int before = failures;
	const char *bad;
	char item[128];

	item[0] = 'x';
	bad = vsc_first_bad_output("pci0:0:0:0/a, card0,efi/efifb", item,
	    sizeof(item));
	CHECK(bad == item && strcmp(item, "card0") == 0,
	    "first malformed output item is named");
	bad = vsc_first_bad_output("pci0:0:0:0/a,pci0:0:0:0/a", item,
	    sizeof(item));
	CHECK(bad == item && strcmp(item, "pci0:0:0:0/a") == 0,
	    "first duplicate output item is named");
	bad = vsc_first_bad_output("pci0:0:0:0/a,,efi/efifb", item,
	    sizeof(item));
	CHECK(bad == item && item[0] == '\0', "empty output item is located");
	bad = vsc_first_bad_output("pci0:0:0:0/a,efi/efifb", item,
	    sizeof(item));
	CHECK(bad == NULL, "valid output list has no offending item");
	CHECK(vsc_first_bad_output(NULL, item, sizeof(item)) == NULL,
	    "NULL output text has no item to name");
	CHECK(vsc_first_bad_output("card0", NULL, 0) == NULL,
	    "missing offending-item storage is refused");
	group_ok(before, "first offending output item");
}

void
test_fb_alignment(void)
{
	unsigned int before = failures;

	CHECK(vsc_fb_alignment(2, 2, 16) == 0, "16-bpp base and stride align");
	CHECK(vsc_fb_alignment(1, 2, 16) == EINVAL, "16-bpp base misaligns");
	CHECK(vsc_fb_alignment(2, 3, 16) == EINVAL, "16-bpp stride misaligns");
	CHECK(vsc_fb_alignment(4, 4, 32) == 0, "32-bpp base and stride align");
	CHECK(vsc_fb_alignment(2, 4, 32) == EINVAL, "32-bpp base misaligns");
	CHECK(vsc_fb_alignment(4, 6, 32) == EINVAL, "32-bpp stride misaligns");
	CHECK(vsc_fb_alignment(1, 1, 24) == 0, "24-bpp needs no pixel alignment");
	CHECK(vsc_fb_alignment(0, 0, 8) == EINVAL, "unsupported bpp is invalid");
	group_ok(before, "framebuffer pixel alignment");
}
