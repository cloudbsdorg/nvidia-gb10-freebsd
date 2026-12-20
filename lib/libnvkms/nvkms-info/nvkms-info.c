/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms-info - list the NVIDIA displays through libnvkms: the GPUs, their
 *   disps, their connectors, the connected displays, the EDID, the preferred
 *   mode and the mode count.  See nvkms-info(8).
 *
 * The tool reads and nothing else: it opens the display device read-only and
 * it sends no modeset and no ownership request.
 */
#include <sys/types.h>

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvkms/nvkms.h>
#include <nvkms/nvkms_json.h>

/* The exit statuses of the tool. */
#define NVKMS_INFO_EXIT_OK	0
#define NVKMS_INFO_EXIT_FAILURE	1
#define NVKMS_INFO_EXIT_USAGE	2

static void
usage(FILE *fp)
{
	fprintf(fp,
	    "usage: nvkms-info [--json] [--schema] [--backend name]\n"
	    "       nvkms-info [--device path]\n"
	    "       nvkms-info --help\n"
	    "\n"
	    "  --json      one JSON document (schema nvkms-info/1); versions\n"
	    "              are strings plus integer parts\n"
	    "  --schema    print the JSON Schema of the document\n"
	    "  --backend   nvkms (the driver) or fake (no hardware);\n"
	    "              default: NVKMS_BACKEND, else nvkms\n"
	    "  --device    the display device to read (default\n"
	    "              /dev/nvidia-modeset)\n"
	    "Exit status: 0 success (including no display), 1 failure (a JSON\n"
	    "error record is printed in the JSON mode), 2 usage.\n");
}

/* The text of one mode. */
static void
text_mode(const nvkms_mode *mode)
{
	printf("%ux%u at %u.%03u Hz", mode->width, mode->height,
	    mode->refresh_hz, mode->refresh_mhz % 1000);
	if (mode->name[0] != '\0')
		printf(" (%s)", mode->name);
	if (mode->interlaced)
		printf(" interlaced");
}

/* One connector: what it is, whether a display is attached to it, its EDID
 * and its modes. */
static void
text_connector(const nvkms_connector *conn)
{
	const nvkms_edid *edid = nvkms_connector_edid(conn);
	nvkms_mode mode;

	printf("    connector: %s, signal %s, %s\n",
	    nvkms_connector_type_text(nvkms_connector_type(conn)),
	    nvkms_signal_format_text(nvkms_connector_signal_format(conn)),
	    nvkms_connector_connected(conn) ? "a display is attached" :
	    "no display");
	if (edid->present) {
		printf("      EDID: %u bytes, %s, manufacturer %s, product "
		    "\"%s\", product id %u, serial %u, made in %u week %u\n",
		    edid->size, edid->valid ? "valid" : "not valid",
		    edid->manufacturer[0] != '\0' ? edid->manufacturer :
		    "unknown", edid->product, edid->product_id, edid->serial,
		    edid->year, edid->week);
	} else {
		printf("      EDID: none\n");
	}
	if (nvkms_connector_preferred_mode(conn, &mode) == NVKMS_OK) {
		printf("      preferred mode: ");
		text_mode(&mode);
		printf("\n");
	} else {
		printf("      preferred mode: none\n");
	}
	printf("      modes: %u\n", nvkms_connector_mode_count(conn));
}

/* One disp: its connectors and its heads. */
static void
text_disp(const nvkms_disp *disp)
{
	unsigned c, h;

	for (c = 0; c < nvkms_disp_connector_count(disp); c++) {
		nvkms_connector *conn = NULL;

		if (nvkms_disp_connector_get(disp, c, &conn) != NVKMS_OK)
			continue;
		text_connector(conn);
	}
	printf("    heads: %u\n", nvkms_disp_head_count(disp));
	for (h = 0; h < nvkms_disp_head_count(disp); h++) {
		nvkms_head *head = NULL;

		if (nvkms_disp_head_get(disp, h, &head) != NVKMS_OK)
			continue;
		printf("      head %u: display %u, connector %u\n",
		    nvkms_head_index(head), nvkms_head_dpy_id(head),
		    nvkms_head_connector_index(head));
	}
}

/* One GPU: its disps.  When the display device could not be allocated, the
 * reason is printed and the GPU is listed with no disp. */
static void
text_gpu(unsigned index, const nvkms_gpu *gpu, const nvkms_device *dev,
    const char *error)
{
	unsigned d;

	printf("  GPU %u: rm_gpu_id %u", index, gpu->rm_gpu_id);
	if (gpu->name[0] != '\0')
		printf(", %s", gpu->name);
	if (gpu->uuid[0] != '\0')
		printf(", %s", gpu->uuid);
	printf("\n");
	if (error != NULL && error[0] != '\0') {
		printf("    no display device: %s\n", error);
		return;
	}
	if (dev == NULL)
		return;
	for (d = 0; d < nvkms_device_disp_count(dev); d++) {
		nvkms_disp *disp = NULL;

		if (nvkms_device_disp_get(dev, d, &disp) != NVKMS_OK)
			continue;
		printf("    disp %u: handle %u, gpu \"%s\"\n", d,
		    nvkms_disp_handle(disp), nvkms_disp_gpu_string(disp));
		text_disp(disp);
	}
}

/* The head of the text listing: the backend the listing came from and the
 * version the driver speaks.  A listing without them cannot be told apart
 * from a machine without a display. */
static void
text_header(const nvkms_ctx *ctx)
{
	const nvrm_version *v = nvkms_driver_version(ctx);

	printf("backend: %s\n", nvkms_backend_name(ctx));
	printf("driver version: %s\n", v->available ? v->string : "unknown");
}

/* The text listing: every GPU, its disps, its connectors and its heads. */
static int
run_text(const nvkms_ctx *ctx)
{
	unsigned g;

	text_header(ctx);
	for (g = 0; g < nvkms_gpu_count(ctx); g++) {
		nvkms_gpu gpu;
		nvkms_device *dev = NULL;
		char err[256];

		if (nvkms_gpu_get(ctx, g, &gpu) != NVKMS_OK)
			continue;
		err[0] = '\0';
		if (nvkms_device_alloc((nvkms_ctx *)ctx, g, &dev, err,
		    sizeof(err)) != NVKMS_OK) {
			text_gpu(g, &gpu, NULL, err);
			continue;
		}
		text_gpu(g, &gpu, dev, NULL);
		(void)nvkms_device_free(dev);
	}
	return (0);
}

/* The JSON document: the same listing, one document. */
static int
run_json(const nvkms_ctx *ctx)
{
	unsigned g;

	nvkms_json_header(stdout, ctx);
	for (g = 0; g < nvkms_gpu_count(ctx); g++) {
		nvkms_gpu gpu;
		nvkms_device *dev = NULL;
		char err[256];
		unsigned d;

		if (nvkms_gpu_get(ctx, g, &gpu) != NVKMS_OK)
			continue;
		err[0] = '\0';
		if (nvkms_device_alloc((nvkms_ctx *)ctx, g, &dev, err,
		    sizeof(err)) != NVKMS_OK)
			dev = NULL;
		nvkms_json_gpu(stdout, g, &gpu, dev != NULL, err);
		if (dev != NULL) {
			for (d = 0; d < nvkms_device_disp_count(dev); d++) {
				nvkms_disp *disp = NULL;

				if (nvkms_device_disp_get(dev, d, &disp) !=
				    NVKMS_OK)
					continue;
				nvkms_json_disp(stdout, d, disp);
			}
			(void)nvkms_device_free(dev);
		}
		nvkms_json_gpu_end(stdout);
	}
	nvkms_json_end(stdout);
	return (0);
}

int
main(int argc, char **argv)
{
	static const struct option longopts[] = {
		{ "json", no_argument, NULL, 'j' },
		{ "schema", no_argument, NULL, 's' },
		{ "backend", required_argument, NULL, 'b' },
		{ "device", required_argument, NULL, 'd' },
		{ "help", no_argument, NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	nvkms_open_opts opts;
	nvkms_ctx *ctx = NULL;
	char err[256];
	int json = 0, schema = 0, ch, rc;

	memset(&opts, 0, sizeof(opts));
	/* The tool reads: it opens the display device read-only. */
	opts.flags = NVKMS_OPEN_READONLY;
	while ((ch = getopt_long(argc, argv, "jsb:d:h", longopts, NULL)) != -1) {
		switch (ch) {
		case 'j':
			json = 1;
			break;
		case 's':
			schema = 1;
			break;
		case 'b':
			opts.backend = optarg;
			break;
		case 'd':
			opts.device_path = optarg;
			break;
		case 'h':
			usage(stdout);
			return (NVKMS_INFO_EXIT_OK);
		default:
			usage(stderr);
			return (NVKMS_INFO_EXIT_USAGE);
		}
	}
	if (optind != argc) {
		usage(stderr);
		return (NVKMS_INFO_EXIT_USAGE);
	}
	if (schema) {
		nvkms_json_schema(stdout);
		return (NVKMS_INFO_EXIT_OK);
	}
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (rc != NVKMS_OK) {
		if (json)
			nvkms_json_error(stdout, rc, err);
		else
			fprintf(stderr, "nvkms-info: %s\n", err);
		return (NVKMS_INFO_EXIT_FAILURE);
	}
	if (json)
		(void)run_json(ctx);
	else
		(void)run_text(ctx);
	nvkms_close(ctx);
	return (NVKMS_INFO_EXIT_OK);
}
