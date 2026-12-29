/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_names.c - the names of the codes: the error codes, the connector
 *   types, the signal formats and the mode sources.  A caller never reads a
 *   number as a word: every code has a name and a sentence.
 *
 * Every value has two words: the name, a stable identifier the JSON uses,
 * and the text, the words a person reads.
 */

#include <stddef.h>
#include <string.h>

#include "nvkms_backend.h"

struct nvkms_name_entry {
	int		code;
	const char	*name;
	const char	*text;
};

static const struct nvkms_name_entry error_names[] = {
	{ NVKMS_OK, "ok", "success" },
	{ NVKMS_E_NOBACKEND, "no_backend", "no usable backend" },
	{ NVKMS_E_OPEN, "open_failed", "cannot open the display device" },
	{ NVKMS_E_VERSION, "version_mismatch",
	    "the driver refused the NVKMS version handshake" },
	{ NVKMS_E_IO, "request_failed", "an NVKMS request failed" },
	{ NVKMS_E_NOMEM, "out_of_memory", "out of memory" },
	{ NVKMS_E_INVAL, "invalid_argument", "invalid argument" },
	{ NVKMS_E_NODEV, "not_found", "no such GPU, disp, connector or head" },
	{ NVKMS_E_NOSUP, "not_supported", "not supported by the backend" },
	{ NVKMS_E_NOENT, "nothing_to_report", "there is nothing to report" },
	{ NVKMS_E_BADINSTANCE, "invalid_rm_device_instance",
	    "the RM device instance of the GPU is missing or outside the range "
	    "NVKMS accepts; see nvkms(3)" },
};

static const struct nvkms_name_entry connector_type_names[] = {
	{ NVKMS_CONN_TYPE_DP, "dp", "DisplayPort" },
	{ NVKMS_CONN_TYPE_VGA, "vga", "VGA" },
	{ NVKMS_CONN_TYPE_DVI_I, "dvi_i", "DVI-I" },
	{ NVKMS_CONN_TYPE_DVI_D, "dvi_d", "DVI-D" },
	{ NVKMS_CONN_TYPE_ADC, "adc", "ADC" },
	{ NVKMS_CONN_TYPE_LVDS, "lvds", "LVDS" },
	{ NVKMS_CONN_TYPE_HDMI, "hdmi", "HDMI" },
	{ NVKMS_CONN_TYPE_USBC, "usbc", "USB-C" },
	{ NVKMS_CONN_TYPE_DSI, "dsi", "DSI" },
	{ NVKMS_CONN_TYPE_DP_SERIALIZER, "dp_serializer",
	    "DisplayPort serialiser" },
	{ NVKMS_CONN_TYPE_UNKNOWN, "unknown", "unknown" },
};

static const struct nvkms_name_entry signal_format_names[] = {
	{ NVKMS_SIG_FORMAT_VGA, "vga", "VGA" },
	{ NVKMS_SIG_FORMAT_LVDS, "lvds", "LVDS" },
	{ NVKMS_SIG_FORMAT_TMDS, "tmds", "TMDS" },
	{ NVKMS_SIG_FORMAT_DP, "dp", "DisplayPort" },
	{ NVKMS_SIG_FORMAT_DSI, "dsi", "DSI" },
	{ NVKMS_SIG_FORMAT_UNKNOWN, "unknown", "unknown" },
};

static const struct nvkms_name_entry mode_source_names[] = {
	{ NVKMS_MODE_SOURCE_UNKNOWN, "unknown", "unknown" },
	{ NVKMS_MODE_SOURCE_EDID, "edid", "the EDID of the display" },
	{ NVKMS_MODE_SOURCE_VESA, "vesa", "the built-in modes of the driver" },
};

/* The entry of a table, or NULL when the code is not in the table. */
static const struct nvkms_name_entry *
find_name(const struct nvkms_name_entry *table, unsigned n, int code)
{
	unsigned i;

	for (i = 0; i < n; i++)
		if (table[i].code == code)
			return (&table[i]);
	return (NULL);
}

/* The name of a code, or "unknown" for a code this version does not know:
 * a caller never reads a number as a word. */
static const char *
name_of(const struct nvkms_name_entry *table, unsigned n, int code)
{
	const struct nvkms_name_entry *e = find_name(table, n, code);

	return (e != NULL ? e->name : "unknown");
}

/* The words of a code, or "unknown" for a code this version does not know. */
static const char *
text_of(const struct nvkms_name_entry *table, unsigned n, int code)
{
	const struct nvkms_name_entry *e = find_name(table, n, code);

	return (e != NULL ? e->text : "unknown");
}

#define NVKMS_ERROR_NAMES	(sizeof(error_names) / sizeof(error_names[0]))
#define NVKMS_CONN_TYPE_NAMES	\
	(sizeof(connector_type_names) / sizeof(connector_type_names[0]))
#define NVKMS_SIG_FORMAT_NAMES	\
	(sizeof(signal_format_names) / sizeof(signal_format_names[0]))
#define NVKMS_MODE_SOURCE_NAMES	\
	(sizeof(mode_source_names) / sizeof(mode_source_names[0]))

const char *
nvkms_error_id(int err)
{
	return (name_of(error_names, NVKMS_ERROR_NAMES, err));
}

const char *
nvkms_strerror(int err)
{
	return (text_of(error_names, NVKMS_ERROR_NAMES, err));
}

const char *
nvkms_connector_type_name(int type)
{
	return (name_of(connector_type_names, NVKMS_CONN_TYPE_NAMES, type));
}

const char *
nvkms_connector_type_text(int type)
{
	return (text_of(connector_type_names, NVKMS_CONN_TYPE_NAMES, type));
}

const char *
nvkms_signal_format_name(int format)
{
	return (name_of(signal_format_names, NVKMS_SIG_FORMAT_NAMES, format));
}

const char *
nvkms_signal_format_text(int format)
{
	return (text_of(signal_format_names, NVKMS_SIG_FORMAT_NAMES, format));
}

const char *
nvkms_mode_source_name(int source)
{
	return (name_of(mode_source_names, NVKMS_MODE_SOURCE_NAMES, source));
}

const char *
nvkms_mode_source_text(int source)
{
	return (text_of(mode_source_names, NVKMS_MODE_SOURCE_NAMES, source));
}
