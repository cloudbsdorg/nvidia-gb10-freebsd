/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_test_display_cases.h - the cases of the connectors, the EDID and the modes.
 *
 * Part of tests/libnvkms/nvkms_test.c, which includes them in order: the
 * parts are the text of one program, not separate objects.
 */

static nvkms_disp *
open_first_disp(nvkms_ctx **result, const char *open_case, const char *alloc_case)
{
	nvkms_ctx *ctx;
	nvkms_device *dev = NULL;
	nvkms_disp *disp = NULL;
	char err[256];

	*result = NULL;
	ctx = open_fake(err, sizeof(err));
	check(ctx != NULL, open_case);
	if (ctx == NULL)
		return (NULL);
	check(nvkms_device_alloc(ctx, 0, &dev, err, sizeof(err)) == NVKMS_OK,
	    alloc_case);
	if (dev == NULL || nvkms_device_disp_get(dev, 0, &disp) != NVKMS_OK) {
		nvkms_close(ctx);
		return (NULL);
	}
	*result = ctx;
	return (disp);
}

static void
test_connectors(void)
{
	nvkms_ctx *ctx;
	nvkms_disp *disp;
	nvkms_connector *conn = NULL;

	disp = open_first_disp(&ctx, "the fake backend opens for the connector test",
	    "the display device is allocated for the connector test");
	if (disp == NULL)
		return;
	(void)nvkms_disp_connector_get(disp, 0, &conn);
	check(nvkms_connector_type(conn) == NVKMS_CONN_TYPE_DP,
	    "the first connector is a DisplayPort");
	check(nvkms_connector_signal_format(conn) == NVKMS_SIG_FORMAT_DP,
	    "the first connector carries the DisplayPort signal");
	check(nvkms_connector_connected(conn) == 1,
	    "the first connector has a display attached");
	(void)nvkms_disp_connector_get(disp, 2, &conn);
	check(nvkms_connector_type(conn) == NVKMS_CONN_TYPE_HDMI,
	    "the third connector is an HDMI");
	check(nvkms_connector_signal_format(conn) == NVKMS_SIG_FORMAT_TMDS,
	    "the third connector carries the TMDS signal");
	check(nvkms_connector_connected(conn) == 0,
	    "the third connector has no display attached");
	nvkms_close(ctx);
}

/* ---- the EDID ------------------------------------------------------------ */

static void
test_edid(void)
{
	nvkms_ctx *ctx;
	nvkms_disp *disp;
	nvkms_connector *conn = NULL;
	const nvkms_edid *edid;

	disp = open_first_disp(&ctx, "the fake backend opens for the EDID test",
	    "the display device is allocated for the EDID test");
	if (disp == NULL)
		return;
	(void)nvkms_disp_connector_get(disp, 0, &conn);
	edid = nvkms_connector_edid(conn);
	check(edid != NULL, "the connector has an EDID");
	if (edid == NULL) {
		nvkms_close(ctx);
		return;
	}
	check(edid->present == 1, "the EDID is there");
	check(edid->valid == 1, "the EDID is valid");
	check(edid->size == 128, "the EDID is 128 bytes");
	check(strcmp(edid->manufacturer, "DEL") == 0,
	    "the EDID names its manufacturer");
	check(edid->product_id == 0x1234, "the EDID has its product code");
	check(strcmp(edid->product, "DELL U2415") == 0,
	    "the EDID has its product name");
	check(edid->serial == 0x00012345, "the EDID has its serial number");
	check(edid->year == 2016, "the EDID has its year of manufacture");
	check(edid->week == 12, "the EDID has its week of manufacture");
	/* The connector without a display has no EDID at all. */
	(void)nvkms_disp_connector_get(disp, 2, &conn);
	edid = nvkms_connector_edid(conn);
	check(edid->present == 0, "a connector without a display has no EDID");
	check(edid->size == 0, "a connector without a display has no EDID bytes");
	check(strcmp(edid->manufacturer, "") == 0,
	    "a connector without a display has no manufacturer");
	nvkms_close(ctx);
}

/* ---- the modes ----------------------------------------------------------- */

static void
test_modes(void)
{
	nvkms_ctx *ctx;
	nvkms_disp *disp;
	nvkms_connector *conn = NULL;
	nvkms_mode mode;

	disp = open_first_disp(&ctx, "the fake backend opens for the mode test",
	    "the display device is allocated for the mode test");
	if (disp == NULL)
		return;
	(void)nvkms_disp_connector_get(disp, 0, &conn);
	check(nvkms_connector_mode_count(conn) == 3,
	    "the connector offers three modes");
	check(nvkms_connector_mode_get(conn, 0, &mode) == NVKMS_OK,
	    "the first mode is readable");
	check(mode.width == 1920 && mode.height == 1080,
	    "the first mode is 1920x1080");
	check(mode.refresh_mhz == 60000, "the first mode is at 60.000 Hz");
	check(mode.refresh_hz == 60, "the first mode is at 60 Hz whole");
	check(mode.pixel_clock_hz == 148500000,
	    "the first mode has its pixel clock");
	check(mode.source == NVKMS_MODE_SOURCE_EDID,
	    "the first mode came from the EDID");
	check(mode.interlaced == 0, "the first mode is not interlaced");
	check(nvkms_connector_mode_get(conn, 3, &mode) == NVKMS_E_NODEV,
	    "a mode out of range is refused");
	check(nvkms_connector_mode_get(conn, 0, NULL) == NVKMS_E_INVAL,
	    "a null mode out is refused");
	check(nvkms_connector_preferred_mode(NULL, &mode) == NVKMS_E_INVAL,
	    "a null connector is refused");
	check(nvkms_connector_preferred_mode(conn, NULL) == NVKMS_E_INVAL,
	    "a null preferred mode out is refused");
	check(nvkms_connector_preferred_mode(conn, &mode) == NVKMS_OK,
	    "the connector has a preferred mode");
	check(mode.preferred == 1, "the preferred mode is marked preferred");
	check(mode.width == 1920 && mode.height == 1080,
	    "the preferred mode is 1920x1080");
	check(mode.refresh_mhz == 60000, "the preferred mode is at 60.000 Hz");
	/* The connector without a display has no mode at all. */
	(void)nvkms_disp_connector_get(disp, 2, &conn);
	check(nvkms_connector_mode_count(conn) == 0,
	    "a connector without a display has no mode");
	check(nvkms_connector_preferred_mode(conn, &mode) == NVKMS_E_NOENT,
	    "a connector without a display has no preferred mode");
	nvkms_close(ctx);
}

/* ---- the versions -------------------------------------------------------- */
