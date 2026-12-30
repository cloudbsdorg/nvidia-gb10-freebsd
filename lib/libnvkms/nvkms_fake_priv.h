/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_fake_priv.h - the fixtures of the fake backend: the display a made-up
 *   driver reports.  The table is test data: a test build links it (make
 *   NVKMS_FAKE_FIXTURES=<file>), the installed library links an empty one.
 */
#ifndef _NVKMS_FAKE_PRIV_H_
#define _NVKMS_FAKE_PRIV_H_

#include <stddef.h>
#include <stdint.h>

#include <nvkms/nvkms.h>

/* One mode of a made-up display. */
typedef struct nvkms_fake_mode {
	uint32_t	width, height;
	uint64_t	pixel_clock_hz;
	uint32_t	refresh_mhz;
	int		preferred;
	int		source;		/* enum nvkms_mode_source */
	char		name[NVKMS_MODE_NAME_MAX];
} nvkms_fake_mode;

/* One connector of a made-up disp. */
typedef struct nvkms_fake_connector {
	uint32_t	handle;
	int		type;		/* enum nvkms_connector_type */
	int		signal_format;	/* enum nvkms_signal_format */
	int		connected;
	uint32_t	dpy_id;		/* the display it drives, 0: none */
	uint32_t	head_mask;	/* the heads of the disp it can drive */
	unsigned	edid_size;
	const uint8_t	*edid;
	int		edid_valid;
	unsigned	nmode;
	const nvkms_fake_mode *mode;
} nvkms_fake_connector;

/* One made-up disp. */
typedef struct nvkms_fake_disp {
	uint32_t	handle;
	char		gpu_string[NVKMS_GPU_STRING_MAX];
	unsigned	nhead;
	unsigned	nconn;
	const nvkms_fake_connector *conn;
} nvkms_fake_disp;

/* One made-up GPU. */
typedef struct nvkms_fake_gpu {
	uint32_t	rm_gpu_id;
	uint32_t	rm_device_instance;	/* what RM reports for the GPU */
	char		name[NVKMS_GPU_NAME_MAX];
	char		uuid[NVKMS_UUID_MAX];
	unsigned	ndisp;
	const nvkms_fake_disp *disp;
} nvkms_fake_gpu;

/* The fixtures the build links: the GPUs, their disps and their connectors,
 * and the version the made-up driver speaks. */
extern const nvkms_fake_gpu *const nvkms_fake_gpus;
extern const unsigned nvkms_fake_gpu_total;
extern const char *const nvkms_fake_driver_version;

/* The fault the fake injects (NVKMS_FAKE_FAIL).  The names are the words the
 * test uses; an unknown name is refused and the message names them. */
#define NVKMS_FAKE_FAIL_OPEN		"open"
#define NVKMS_FAKE_FAIL_LIST		"list"
#define NVKMS_FAKE_FAIL_NOGPU		"nogpu"
#define NVKMS_FAKE_FAIL_VERSION		"version"
#define NVKMS_FAKE_FAIL_ALLOC		"alloc"
#define NVKMS_FAKE_FAIL_DISP		"disp"
#define NVKMS_FAKE_FAIL_CONNECTOR	"connector"
#define NVKMS_FAKE_FAIL_DPY		"dpy"
#define NVKMS_FAKE_FAIL_MODES		"modes"
#define NVKMS_FAKE_FAIL_FREE		"free"

/* The names of the faults, for the message about an unknown one. */
void	nvkms_fake_fail_names(char *buf, size_t len);

#endif /* _NVKMS_FAKE_PRIV_H_ */
