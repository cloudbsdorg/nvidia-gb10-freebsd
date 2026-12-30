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

#include <stdbool.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvkms/nvkms.h>
#include <nvkms/nvkms_json.h>

#include "../nvkms_text.h"

/* The exit statuses of the tool. */
#define NVKMS_INFO_EXIT_OK	0
#define NVKMS_INFO_EXIT_FAILURE	1
#define NVKMS_INFO_EXIT_USAGE	2

static void
usage(FILE *fp)
{
	fprintf(fp,
	    "usage: nvkms-info [--json | --schema] [--backend name]\n"
	    "                   [--device path]\n"
	    "       nvkms-info --help\n"
	    "\n"
	    "  --json      one JSON document (schema nvkms-info/2); versions\n"
	    "              are strings plus integer parts\n"
	    "  --schema    print the JSON Schema of the document\n"
	    "  --backend   nvkms (the driver) or fake (no hardware);\n"
	    "              default: NVKMS_BACKEND, else nvkms;\n"
	    "              fake requires explicit selection\n"
	    "  --device    the display device to read (default\n"
	    "              /dev/nvidia-modeset)\n"
	    "Exit status: 0 success (including an empty inventory), 1 failure\n"
	    "(including partial results), 2 usage.\n");
}

/* Print byte strings from the driver and environment safely on a terminal. */
static void
text_string(FILE *fp, const char *s)
{
	for (; *s != '\0'; s++)
		(void)fputc(nvkms_printable_byte((unsigned char)*s), fp);
}

/* The text of one mode. */
static void
text_mode(const nvkms_mode *mode)
{
	printf("%ux%u at %u.%03u Hz", mode->width, mode->height,
	    mode->refresh_hz, mode->refresh_mhz % NVKMS_MILLIHZ_PER_HZ);
	if (mode->name[0] != '\0') {
		printf(" (");
		text_string(stdout, mode->name);
		printf(")");
	}
	if (mode->interlaced)
		printf(" interlaced");
}

/* One connector: what it is, whether a display is attached to it, its EDID
 * and its modes. */
static void
text_connector(unsigned index, const nvkms_connector *conn)
{
	const nvkms_edid *edid = nvkms_connector_edid(conn);
	uint32_t mask = nvkms_connector_possible_heads(conn);
	unsigned h;
	nvkms_mode mode;

	printf("    connector %u: %s, signal %s, %s\n", index,
	    nvkms_connector_type_text(nvkms_connector_type(conn)),
	    nvkms_signal_format_text(nvkms_connector_signal_format(conn)),
	    nvkms_connector_connected(conn) ? "a display is attached" :
	    "no display");
	printf("      possible heads:");
	for (h = 0; h < NVKMS_MAX_HEADS; h++) {
		if ((mask & (UINT32_C(1) << h)) != 0)
			printf(" %u", h);
	}
	printf("%s\n", mask == 0 ? " none" : "");
	if (!edid->present) {
		printf("      EDID: none\n");
	} else if (edid->size < NVKMS_EDID_BASE_BLOCK_SIZE) {
		printf("      EDID: incomplete (%u of %u base-block bytes)\n",
		    edid->size, NVKMS_EDID_BASE_BLOCK_SIZE);
	} else if (!edid->valid) {
		printf("      EDID: %u bytes, invalid\n", edid->size);
	} else {
		printf("      EDID: %u bytes, valid, manufacturer %s, product "
		    "\"%s\", product id %u, serial %u, made in %u week %u\n",
		    edid->size,
		    edid->manufacturer[0] != '\0' ? edid->manufacturer :
		    "unknown", edid->product, edid->product_id, edid->serial,
		    edid->year, edid->week);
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

	printf("    display scope: %s (DisplayPort MST displays excluded)\n",
	    nvkms_disp_display_scope(disp));
	for (c = 0; c < nvkms_disp_connector_count(disp); c++) {
		nvkms_connector *conn = NULL;

		if (nvkms_disp_connector_get(disp, c, &conn) != NVKMS_OK)
			continue;
		text_connector(c, conn);
	}
	printf("    heads: %u\n", nvkms_disp_head_count(disp));
	for (h = 0; h < nvkms_disp_head_count(disp); h++) {
		nvkms_head *head = NULL;

		if (nvkms_disp_head_get(disp, h, &head) != NVKMS_OK)
			continue;
		printf("      head %u: active route unknown\n", nvkms_head_index(head));
	}
}

/* One GPU: its disps.  When the display device could not be allocated, the
 * reason is printed and the GPU is listed with no disp. */
static void
text_gpu(unsigned index, const nvkms_gpu *gpu, nvkms_disp *const *disps,
    unsigned count, const char *error)
{
	unsigned d;

	printf("  GPU %u:", index);
	if (gpu != NULL) {
		printf(" rm_gpu_id %u", gpu->rm_gpu_id);
		if (gpu->name[0] != '\0')
			printf(", %s", gpu->name);
		if (gpu->uuid[0] != '\0')
			printf(", %s", gpu->uuid);
	}
	printf("\n");
	if (error != NULL) {
		printf("    display inventory failed: ");
		text_string(stdout, error);
		printf("\n");
	}
	for (d = 0; d < count; d++) {
		printf("    disp %u: handle %u, gpu \"%s\"\n", d,
		    nvkms_disp_handle(disps[d]), nvkms_disp_gpu_string(disps[d]));
		text_disp(disps[d]);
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
	printf("driver version: ");
	text_string(stdout, v->available ? v->string : "unknown");
	printf("\n");
}

/* Gather the disp objects before formatting a complete GPU record. */
static int
get_disps(const nvkms_device *dev, nvkms_disp **disps, unsigned *count,
    char *err, size_t len)
{
	unsigned d, n = nvkms_device_disp_count(dev);

	if (n > NVKMS_MAX_DISPS_PER_GPU) {
		(void)snprintf(err, len, "too many display objects");
		return (NVKMS_E_IO);
	}
	for (d = 0; d < n; d++) {
		int rc = nvkms_device_disp_get(dev, d, &disps[d]);

		if (rc != NVKMS_OK) {
			(void)snprintf(err, len,
			    "cannot read disp %u (%s); retry the inventory",
			    d, nvkms_error_id(rc));
			return (rc);
		}
	}
	*count = n;
	return (NVKMS_OK);
}

static void
json_gpu(unsigned index, const nvkms_gpu *gpu, const nvkms_device *dev,
    nvkms_disp *const *disps, unsigned count, const char *error)
{
	unsigned d;

	nvkms_json_gpu(stdout, index, gpu, dev != NULL, error);
	for (d = 0; d < count; d++)
		nvkms_json_disp(stdout, d, disps[d]);
	nvkms_json_gpu_end(stdout);
}

static int
query_gpu(nvkms_ctx *ctx, unsigned index, const nvkms_gpu **identified,
    nvkms_gpu *gpu, nvkms_device **dev, char *err, size_t len)
{
	int rc;

	rc = nvkms_gpu_get(ctx, index, gpu);
	if (rc != NVKMS_OK) {
		(void)snprintf(err, len,
		    "cannot read GPU %u identity (%s); retry the inventory",
		    index, nvkms_error_id(rc));
		return (rc);
	}
	*identified = gpu;
	return (nvkms_device_alloc(ctx, index, dev, err, len));
}

static int
run_inventory(nvkms_ctx *ctx, bool json)
{
	unsigned g, ngpu = nvkms_gpu_count(ctx);
	int status = NVKMS_INFO_EXIT_OK;

	if (json)
		nvkms_json_header(stdout, ctx);
	else {
		text_header(ctx);
		if (ngpu == 0)
			puts("No GPUs found.");
	}
	for (g = 0; g < ngpu; g++) {
		nvkms_gpu gpu;
		const nvkms_gpu *identified = NULL;
		nvkms_device *dev = NULL;
		nvkms_disp *disps[NVKMS_MAX_DISPS_PER_GPU];
		unsigned count = 0;
		char err[256] = "";
		const char *error = NULL;
		int rc;

		rc = query_gpu(ctx, g, &identified, &gpu, &dev, err, sizeof(err));
		if (rc == NVKMS_OK)
			rc = get_disps(dev, disps, &count, err, sizeof(err));
		if (rc != NVKMS_OK) {
			status = NVKMS_INFO_EXIT_FAILURE;
			error = err[0] != '\0' ? err : nvkms_error_id(rc);
		}
		if (json)
			json_gpu(g, identified, dev, disps, count, error);
		else
			text_gpu(g, identified, disps, count, error);
		/* A refused release is a failure of the run (what was read is
		 * still valid, and was printed above). */
		if (dev != NULL && nvkms_device_free(dev) != NVKMS_OK) {
			status = NVKMS_INFO_EXIT_FAILURE;
			fprintf(stderr, "nvkms-info: GPU %u: the driver did not "
			    "release the device handle\n", g);
		}
	}
	if (json)
		nvkms_json_end(stdout);
	return (status);
}

static int
output_status(int status)
{
	if (fflush(stdout) != 0 || ferror(stdout)) {
		fprintf(stderr, "nvkms-info: output write failed\n");
		return (NVKMS_INFO_EXIT_FAILURE);
	}
	return (status);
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
			return (output_status(NVKMS_INFO_EXIT_OK));
		default:
			usage(stderr);
			return (NVKMS_INFO_EXIT_USAGE);
		}
	}
	if (optind != argc || (json && schema)) {
		usage(stderr);
		return (NVKMS_INFO_EXIT_USAGE);
	}
	if (schema) {
		nvkms_json_schema(stdout);
		return (output_status(NVKMS_INFO_EXIT_OK));
	}
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (rc != NVKMS_OK) {
		if (json)
			nvkms_json_error(stdout, rc, err);
		else {
			fprintf(stderr, "nvkms-info: ");
			text_string(stderr, err);
			fprintf(stderr, "\n");
		}
		return (rc == NVKMS_E_INVAL ? NVKMS_INFO_EXIT_USAGE : NVKMS_INFO_EXIT_FAILURE);
	}
	rc = run_inventory(ctx, json);
	nvkms_close(ctx);
	return (output_status(rc));
}
