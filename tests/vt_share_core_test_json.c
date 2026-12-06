/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

/* What a status document is rendered from. */
struct status_input {
	const struct vsc_config *cfg;
	const struct vsc_output *outs;
	unsigned int n;
	uint32_t cw, ch;
	const char *const *absent;
	unsigned int nabsent;
};

static int
write_status(const char *path, const struct status_input *in,
    char **rendered)
{
	struct sbuf *sb;
	FILE *file;
	int rc, finish_rc;
	const char *data = "{}";

	*rendered = NULL;
	sb = sbuf_new(NULL, NULL, 256, SBUF_AUTOEXTEND);
	CHECK(sb != NULL, "allocate status sbuf");
	if (sb == NULL)
		return (ENOMEM);
	rc = vsc_status_json(sb, in->cfg, in->outs, in->n, in->cw, in->ch,
	    in->absent, in->nabsent);
	finish_rc = sbuf_finish(sb);
	CHECK(rc == 0 && finish_rc == 0, "status JSON sbuf success");
	if (rc == 0 && finish_rc == 0) {
		data = sbuf_data(sb);
		*rendered = malloc(strlen(data) + 1);
		CHECK(*rendered != NULL, "copy rendered JSON");
		if (*rendered != NULL)
			strcpy(*rendered, data);
	}
	file = fopen(path, "w");
	CHECK(file != NULL, "open JSON output");
	if (file != NULL) {
		CHECK(fwrite(data, 1, strlen(data), file) == strlen(data),
		    "write JSON output");
		CHECK(fclose(file) == 0, "close JSON output");
	}
	sbuf_delete(sb);
	return (rc);
}

void
test_json(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output outs[2];
	const char *absent[1];
	uint32_t cw, ch;
	char *document, *escaped;
	char tiny_buffer[8];
	struct sbuf tiny;
	struct status_input in;
	int rc;

	vsc_config_default(&cfg);
	CHECK(vsc_parse_mode(&cfg, "list") == 0, "JSON list mode");
	CHECK(vsc_parse_outputs(&cfg,
	    "pci0:0:0:0/a,pci0:0:0:0/retired,pci0:0:0:0/missing") == 0,
	    "JSON configured outputs");
	outs[0] = make_output("pci0:0:0:0/a");
	outs[0].firmware = 1;
	outs[0].verified = 1;
	snprintf(outs[0].memattr, sizeof(outs[0].memattr), "WB");
	outs[1] = make_output("pci0:0:0:0/retired");
	outs[1].retired = 1;
	outs[1].bpp = 16;
	outs[1].width = 1280;
	outs[1].height = 720;
	outs[1].stride = 2560;
	outs[1].roff = 11;
	outs[1].rlen = 5;
	outs[1].goff = 5;
	outs[1].glen = 6;
	outs[1].blen = 5;
	snprintf(outs[1].reason, sizeof(outs[1].reason), "retired for test");
	absent[0] = "pci0:0:0:0/missing";
	CHECK(vsc_select(&cfg, outs, 2) == 1, "JSON selection");
	CHECK(vsc_layout(&cfg, outs, 2, &cw, &ch, VSC_CANVAS_MAX_WIDTH,
	    VSC_CANVAS_MAX_HEIGHT) == 1, "JSON layout");
	in.cfg = &cfg;
	in.outs = outs;
	in.n = 2;
	in.cw = cw;
	in.ch = ch;
	in.absent = absent;
	in.nabsent = 1;
	document = NULL;
	rc = write_status(json_path, &in, &document);
	CHECK(rc == 0, "two-output plus absent JSON generated");
	if (document != NULL) {
		CHECK(strstr(document, "\"schema\":\"vt-share-status-1\"") != NULL,
		    "schema identifier present");
		CHECK(strstr(document, "\"state\":\"absent\"") != NULL,
		    "absent output present");
		CHECK(strstr(document,
		    "\"reason\":\"no output with this id is registered\"") != NULL,
		    "absent reason present");
		free(document);
	}

	snprintf(outs[0].reason, sizeof(outs[0].reason),
	    "say \"quoted\" \\ path\n\t%c", 1);
	escaped = NULL;
	rc = write_status(escape_path, &in, &escaped);
	CHECK(rc == 0, "escaped JSON generated");
	if (escaped != NULL) {
		CHECK(strstr(escaped, "say \\\"quoted\\\" \\\\ path") != NULL,
		    "quote and backslash escaped");
		CHECK(strstr(escaped, "\\u000A\\u0009\\u0001") != NULL,
		    "control bytes escaped as Unicode");
		free(escaped);
	}

	sbuf_new(&tiny, tiny_buffer, sizeof(tiny_buffer), 0);
	CHECK(vsc_status_json(&tiny, &cfg, outs, 2, cw, ch, absent, 1) != 0,
	    "fixed short sbuf error is returned");
	sbuf_delete(&tiny);
	group_ok(before, "status JSON generation and escaping");
}
