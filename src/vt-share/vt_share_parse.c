/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

void
vsc_config_default(struct vsc_config *cfg)
{

	memset(cfg, 0, sizeof(*cfg));
	cfg->mode = VSC_MODE_ALL;
	cfg->canvas.kind = VSC_CANVAS_AUTO;
	strcpy(cfg->primary, VSC_PRIMARY_FIRMWARE);
}

int
vsc_parse_mode(struct vsc_config *cfg, const char *text)
{
	enum vsc_mode mode;

	if (cfg == NULL || text == NULL)
		return (EINVAL);
	if (strcmp(text, "all") == 0)
		mode = VSC_MODE_ALL;
	else if (strcmp(text, "primary") == 0)
		mode = VSC_MODE_PRIMARY;
	else if (strcmp(text, "list") == 0)
		mode = VSC_MODE_LIST;
	else
		return (EINVAL);
	cfg->mode = mode;
	return (0);
}

/* The next comma separated item of text, trimmed of white space. */
static void
vsc_next_item(const char **cursor, const char **start, size_t *length)
{
	const char *p, *first, *last;

	p = *cursor;
	first = p;
	while (*p != '\0' && *p != ',')
		p++;
	last = p;
	while (first < last && vsc_space(*first))
		first++;
	while (last > first && vsc_space(last[-1]))
		last--;
	*cursor = p;
	*start = first;
	*length = (size_t)(last - first);
}

/* Adds one item to the parsed list when it is a valid, new output id. */
static int
vsc_add_item(char parsed[][VSC_ID_MAX], unsigned int count, const char *start,
    size_t length)
{
	char item[VSC_ID_MAX];
	unsigned int previous;

	if (length == 0 || length >= VSC_ID_MAX || count >= VSC_MAX_OUTPUTS)
		return (EINVAL);
	memcpy(item, start, length);
	item[length] = '\0';
	if (!vsc_id_valid(item))
		return (EINVAL);
	/* Time: O(outputs already parsed). Space: O(1). */
	for (previous = 0; previous < count; previous++) {
		if (strcmp(parsed[previous], item) == 0)
			return (EINVAL);
	}
	strcpy(parsed[count], item);
	return (0);
}

static void
vsc_report_bad(char *bad, size_t bad_size, const char *start, size_t length)
{
	size_t copied;

	if (bad == NULL || bad_size == 0)
		return;
	copied = length < bad_size - 1 ? length : bad_size - 1;
	memcpy(bad, start, copied);
	bad[copied] = '\0';
}

static int
vsc_parse_outputs_impl(struct vsc_config *cfg, const char *text, char *bad,
    size_t bad_size)
{
	char parsed[VSC_MAX_OUTPUTS][VSC_ID_MAX];
	const char *p, *start;
	unsigned int count;
	size_t length;

	if (bad != NULL && bad_size != 0)
		bad[0] = '\0';
	if (cfg == NULL || text == NULL)
		return (EINVAL);
	memset(parsed, 0, sizeof(parsed));
	count = 0;
	p = text;
	/* Time: O(input length * VSC_MAX_OUTPUTS). Space: O(VSC_MAX_OUTPUTS * VSC_ID_MAX). */
	while (*text != '\0') {	/* an empty list selects no output */
		vsc_next_item(&p, &start, &length);
		if (vsc_add_item(parsed, count, start, length) != 0) {
			vsc_report_bad(bad, bad_size, start, length);
			return (EINVAL);
		}
		count++;
		if (*p == '\0')
			break;
		p++;
	}
	memset(cfg->outputs, 0, sizeof(cfg->outputs));
	memcpy(cfg->outputs, parsed, sizeof(parsed));
	cfg->noutputs = count;
	return (0);
}

const char *
vsc_first_bad_output(const char *text, char *item, size_t size)
{
	struct vsc_config config;

	if (text == NULL || item == NULL || size == 0)
		return (NULL);
	if (vsc_parse_outputs_impl(&config, text, item, size) != 0)
		return (item);
	return (NULL);
}

int
vsc_fb_alignment(uintptr_t vbase, uint32_t stride, uint32_t bpp)
{
	uint32_t pixel;

	if (bpp == VSC_BPP_RGB24)
		return (0);
	if (bpp != VSC_BPP_RGB16 && bpp != VSC_BPP_XRGB32)
		return (EINVAL);
	pixel = bpp / VSC_BYTE_BITS;
	if (vbase % pixel != 0 || stride % pixel != 0)
		return (EINVAL);
	return (0);
}

int
vsc_parse_outputs(struct vsc_config *cfg, const char *text)
{

	return (vsc_parse_outputs_impl(cfg, text, NULL, 0));
}

int
vsc_parse_primary(struct vsc_config *cfg, const char *text)
{
	char primary[VSC_ID_MAX];
	size_t length;

	if (cfg == NULL || text == NULL)
		return (EINVAL);
	if (strcmp(text, VSC_PRIMARY_FIRMWARE) != 0 && !vsc_id_valid(text))
		return (EINVAL);
	length = strlen(text);
	if (length >= sizeof(primary))
		return (EINVAL);
	memcpy(primary, text, length + 1);
	memcpy(cfg->primary, primary, sizeof(primary));
	return (0);
}

int
vsc_parse_scale(struct vsc_config *cfg, const char *text)
{
	unsigned int scale;

	if (cfg == NULL || text == NULL)
		return (EINVAL);
	if (strcmp(text, "auto") == 0) {
		scale = 0;
	} else {
		if (text[0] < '1' || text[0] > '0' + VSC_SCALE_MAX || text[1] != '\0')
			return (EINVAL);
		scale = (unsigned int)(text[0] - '0');
	}
	cfg->scale = scale;
	return (0);
}

int
vsc_parse_canvas(struct vsc_config *cfg, const char *text)
{
	struct vsc_canvas_req canvas;
	const char *separator, *p;

	if (cfg == NULL || text == NULL)
		return (EINVAL);
	if (strcmp(text, "auto") == 0) {
		canvas.kind = VSC_CANVAS_AUTO;
		canvas.w = 0;
		canvas.h = 0;
	} else if (strcmp(text, "primary") == 0) {
		canvas.kind = VSC_CANVAS_PRIMARY;
		canvas.w = 0;
		canvas.h = 0;
	} else {
		separator = text;
		while (*separator != '\0' && *separator != 'x')
			separator++;
		if (*separator != 'x')
			return (EINVAL);
		p = separator + 1;
		while (vsc_digit(*p))
			p++;
		if (*p != '\0' || vsc_decimal(text, separator,
		    VSC_CANVAS_MAX_WIDTH, &canvas.w) != 0 ||
		    vsc_decimal(separator + 1, p, VSC_CANVAS_MAX_HEIGHT,
		    &canvas.h) != 0 || canvas.w == 0 || canvas.h == 0)
			return (EINVAL);
		canvas.kind = VSC_CANVAS_FIXED;
	}
	cfg->canvas = canvas;
	return (0);
}
