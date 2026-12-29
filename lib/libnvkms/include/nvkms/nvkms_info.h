/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_info.h - libnvkms: what a display reports: the error codes, the
 *   connector types, the signal formats, the mode sources, the display model
 *   (GPU, disp, connector, head, mode, EDID) and the names of the codes.
 */
#ifndef _NVKMS_NVKMS_INFO_H_
#define _NVKMS_NVKMS_INFO_H_

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>

/* Return values.  0 is success. */
enum nvkms_error {
	NVKMS_OK = 0,
	NVKMS_E_NOBACKEND,	/* no usable backend or invalid environment selection */
	NVKMS_E_OPEN,		/* the modeset device could not be opened */
	NVKMS_E_VERSION,	/* the NVKMS version handshake was refused */
	NVKMS_E_IO,		/* an NVKMS request failed */
	NVKMS_E_NOMEM,
	NVKMS_E_INVAL,		/* a bad argument */
	NVKMS_E_NODEV,		/* no such GPU, disp, connector or head */
	NVKMS_E_NOSUP,		/* the backend does not provide it */
	NVKMS_E_NOENT,		/* there is nothing to report */
	NVKMS_E_BADINSTANCE,	/* missing or invalid RM device instance */
	NVKMS_E__COUNT
};

/* The connector types the driver reports. */
enum nvkms_connector_type {
	NVKMS_CONN_TYPE_DP = 0,
	NVKMS_CONN_TYPE_VGA,
	NVKMS_CONN_TYPE_DVI_I,
	NVKMS_CONN_TYPE_DVI_D,
	NVKMS_CONN_TYPE_ADC,
	NVKMS_CONN_TYPE_LVDS,
	NVKMS_CONN_TYPE_HDMI,
	NVKMS_CONN_TYPE_USBC,
	NVKMS_CONN_TYPE_DSI,
	NVKMS_CONN_TYPE_DP_SERIALIZER,
	NVKMS_CONN_TYPE_UNKNOWN,
	NVKMS_CONN_TYPE__COUNT
};

/* The signal format of a connector. */
enum nvkms_signal_format {
	NVKMS_SIG_FORMAT_VGA = 0,
	NVKMS_SIG_FORMAT_LVDS,
	NVKMS_SIG_FORMAT_TMDS,
	NVKMS_SIG_FORMAT_DP,
	NVKMS_SIG_FORMAT_DSI,
	NVKMS_SIG_FORMAT_UNKNOWN,
	NVKMS_SIG_FORMAT__COUNT
};

/* Where a mode came from. */
enum nvkms_mode_source {
	NVKMS_MODE_SOURCE_UNKNOWN = 0,
	NVKMS_MODE_SOURCE_EDID,
	NVKMS_MODE_SOURCE_VESA,
	NVKMS_MODE_SOURCE__COUNT
};

__BEGIN_DECLS
/* The names of the codes: a stable identifier, and a sentence for a person.
 * An unknown code names itself, so a caller never reads a number as a word. */
const char	*nvkms_error_id(int err);
const char	*nvkms_strerror(int err);
const char	*nvkms_connector_type_name(int type);
const char	*nvkms_connector_type_text(int type);
const char	*nvkms_signal_format_name(int format);
const char	*nvkms_signal_format_text(int format);
const char	*nvkms_mode_source_name(int source);
const char	*nvkms_mode_source_text(int source);
__END_DECLS

/* The limits of the model.  They are the limits of the NVKMS interface the
 * library speaks, not measurements of a machine. */
#define NVKMS_MAX_GPUS		32
#define NVKMS_MAX_DISPS_PER_GPU	8
#define NVKMS_MAX_CONNS_PER_DISP	16
#define NVKMS_MAX_HEADS	8
#define NVKMS_MAX_MODES_PER_CONNECTOR	512
#define NVKMS_EDID_BASE_BLOCK_SIZE	128	/* EDID base block, in bytes */
#define NVKMS_EDID_MAX		2048	/* the EDID buffer the driver reports */
#define NVKMS_MODE_NAME_MAX	32	/* the name of a mode, with the NUL */
#define NVKMS_GPU_NAME_MAX	80	/* the name of a GPU, with the NUL */
#define NVKMS_UUID_MAX		64	/* the UUID of a GPU, with the NUL */
#define NVKMS_GPU_STRING_MAX	80	/* the GPU string of a disp, with the NUL */
#define NVKMS_EDID_MANUFACTURER_MAX	4	/* three letters and the NUL */
#define NVKMS_EDID_PRODUCT_MAX		16	/* the product name, with the NUL */

/* One mode of a connector.  The timings are the ones the driver reports. */
/* Conversion from the NVKMS refresh unit to whole hertz. */
#define NVKMS_MILLIHZ_PER_HZ	1000

typedef struct nvkms_mode {
	uint32_t	width, height;
	uint64_t	pixel_clock_hz;
	/* The refresh rate twice: refresh_hz is the whole number of hertz,
	 * refresh_mhz the thousandths, so 59.940 Hz is 59 and 59940. */
	uint32_t	refresh_hz;
	uint32_t	refresh_mhz;
	uint32_t	h_total, h_sync_start, h_sync_end;
	uint32_t	v_total, v_sync_start, v_sync_end;
	int		interlaced;
	int		preferred;	/* the EDID marks this mode preferred */
	int		source;		/* enum nvkms_mode_source */
	char		name[NVKMS_MODE_NAME_MAX];
} nvkms_mode;

/* The EDID of a connector, and what was read out of it. */
typedef struct nvkms_edid {
	unsigned	size;		/* the bytes in buffer */
	int		valid;		/* the driver says the EDID is valid */
	int		present;	/* the driver reported an EDID at all */
	char		manufacturer[NVKMS_EDID_MANUFACTURER_MAX];
	uint16_t	product_id;
	char		product[NVKMS_EDID_PRODUCT_MAX];
	uint32_t	serial;
	unsigned	year;
	unsigned	week;
	uint8_t		buffer[NVKMS_EDID_MAX];
} nvkms_edid;

/* One GPU: the RM device id and what the driver knows about it. */
typedef struct nvkms_gpu {
	uint32_t	rm_gpu_id;
	char		name[NVKMS_GPU_NAME_MAX];
	char		uuid[NVKMS_UUID_MAX];
} nvkms_gpu;

#endif /* _NVKMS_NVKMS_INFO_H_ */
