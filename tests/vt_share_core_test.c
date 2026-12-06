/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

int
main(int argc, char **argv)
{

	if (argc != 3) {
		fprintf(stderr, "usage: %s STATUS.json ESCAPED.json\n", argv[0]);
		return (2);
	}
	json_path = argv[1];
	escape_path = argv[2];
	test_version();
	test_ids();
	test_connector_and_decimal();
	test_parsers();
	test_bad_output_item();
	test_fb_alignment();
	test_formatters();
	test_absent();
	test_selection_basic();
	test_selection_retire();
	test_selection_firmware_gpu();
	test_selection_permutations();
	test_layout();
	test_blit();
	test_blit_guards();
	test_json();
	test_backend_release();
	if (failures != 0) {
		printf("not ok - %u of %u checks failed\n", failures, checks);
		return (1);
	}
	printf("ok   all %u checks passed\n", checks);
	return (0);
}
