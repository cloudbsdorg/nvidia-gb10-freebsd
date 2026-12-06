/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

static int
vsc_format_string(char *buffer, size_t size, const char *text)
{
	size_t length;

	if (buffer == NULL || text == NULL)
		return (EINVAL);
	length = strlen(text);
	if (length >= size)
		return (EINVAL);
	memcpy(buffer, text, length + 1);
	return (0);
}

int
vsc_format_mode(const struct vsc_config *cfg, char *buffer, size_t size)
{
	const char *text;

	if (cfg == NULL)
		return (EINVAL);
	switch (cfg->mode) {
	case VSC_MODE_ALL:
		text = "all";
		break;
	case VSC_MODE_PRIMARY:
		text = "primary";
		break;
	case VSC_MODE_LIST:
		text = "list";
		break;
	default:
		return (EINVAL);
	}
	return (vsc_format_string(buffer, size, text));
}

int
vsc_format_outputs(const struct vsc_config *cfg, char *buffer, size_t size)
{
	size_t needed, length, position;
	unsigned int i;

	if (cfg == NULL || buffer == NULL || cfg->noutputs > VSC_MAX_OUTPUTS)
		return (EINVAL);
	needed = 1;
	/* Time: O(outputs * id length). Space: O(1). */
	for (i = 0; i < cfg->noutputs; i++) {
		if (!vsc_id_valid(cfg->outputs[i]))
			return (EINVAL);
		length = strlen(cfg->outputs[i]);
		needed += length + (i == 0 ? 0 : 1);
	}
	if (needed > size)
		return (EINVAL);
	position = 0;
	/* Time: O(outputs * id length). Space: O(1). */
	for (i = 0; i < cfg->noutputs; i++) {
		if (i != 0)
			buffer[position++] = ',';
		length = strlen(cfg->outputs[i]);
		memcpy(buffer + position, cfg->outputs[i], length);
		position += length;
	}
	buffer[position] = '\0';
	return (0);
}

int
vsc_format_primary(const struct vsc_config *cfg, char *buffer, size_t size)
{

	if (cfg == NULL)
		return (EINVAL);
	if (cfg->primary[0] == '\0')
		return (vsc_format_string(buffer, size, VSC_PRIMARY_FIRMWARE));
	return (vsc_format_string(buffer, size, cfg->primary));
}

int
vsc_format_scale(const struct vsc_config *cfg, char *buffer, size_t size)
{
	char text[VSC_SCALE_TEXT_SIZE];

	if (cfg == NULL)
		return (EINVAL);
	if (cfg->scale == 0)
		return (vsc_format_string(buffer, size, "auto"));
	if (cfg->scale > VSC_SCALE_MAX)
		return (EINVAL);
	text[0] = (char)('0' + cfg->scale);
	text[1] = '\0';
	return (vsc_format_string(buffer, size, text));
}

static size_t
vsc_put_decimal(char *buffer, size_t position, uint32_t value)
{
	char reverse[VSC_UINT_DIGITS];
	unsigned int digits, i;

	digits = 0;
	/* Time: O(number of decimal digits). Space: O(1). */
	do {
		reverse[digits++] = (char)('0' + value % VSC_RADIX);
		value /= VSC_RADIX;
	} while (value != 0);
	/* Time: O(number of decimal digits). Space: O(1). */
	for (i = 0; i < digits; i++)
		buffer[position++] = reverse[digits - i - 1];
	return (position);
}

int
vsc_format_canvas(const struct vsc_config *cfg, char *buffer, size_t size)
{
	char text[24];
	size_t position;

	if (cfg == NULL)
		return (EINVAL);
	switch (cfg->canvas.kind) {
	case VSC_CANVAS_AUTO:
		return (vsc_format_string(buffer, size, "auto"));
	case VSC_CANVAS_PRIMARY:
		return (vsc_format_string(buffer, size, "primary"));
	case VSC_CANVAS_FIXED:
		if (cfg->canvas.w == 0 || cfg->canvas.h == 0 ||
		    cfg->canvas.w > VSC_CANVAS_MAX_WIDTH ||
		    cfg->canvas.h > VSC_CANVAS_MAX_HEIGHT)
			return (EINVAL);
		position = vsc_put_decimal(text, 0, cfg->canvas.w);
		text[position++] = 'x';
		position = vsc_put_decimal(text, position, cfg->canvas.h);
		text[position] = '\0';
		return (vsc_format_string(buffer, size, text));
	default:
		return (EINVAL);
	}
}
