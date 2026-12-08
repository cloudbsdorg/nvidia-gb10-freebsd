/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test.c - the main file of the unit test for the cuda-native
 * fatbin container reader and writer.  The test builds containers with the
 * writer, reads them back with the reader and checks that every refusal the
 * reader promises happens, each with its own named error.  It also opens a
 * file given on the command line, so a shell test can drive the same checks
 * from outside and a mutant reader can be caught.
 *
 * usage: fatbin_reader_test          run the unit checks
 *        fatbin_reader_test FILE     open FILE and print what the reader says
 *        fatbin_reader_test --write-cases DIR
 *                                    write the crafted containers into DIR
 *
 * Exit status: the number of failed checks.
 *
 * The concerns are one file each.  The order below is load-bearing: each part
 * uses what the parts before it define, and no part compiles on its own.
 */
#include "fatbin_reader_test_support.c"
#include "fatbin_reader_test_refusals.c"
#include "fatbin_reader_test_round_trip.c"
#include "fatbin_reader_test_raw.c"
#include "fatbin_reader_test_cases.c"
#include "fatbin_reader_test_value_rules.c"
#include "fatbin_reader_test_open.c"

int
main(int argc, char **argv)
{
	uint8_t *container;
	size_t size = 0;
	size_t members = 0;
	size_t ptx_size = 0;
	int rc;

	if (argc > 2 && strcmp(argv[1], "--write-cases") == 0) {
		container = build_container(&size, &members, &ptx_size);
		if (container == NULL) {
			fprintf(stderr, "cannot build a container\n");
			return 1;
		}
		/* Every container the shell test drives the tools over is
		 * built here: one place knows how to break one. */
		check_short_input(container);
		check_header_errors(container, size);
		check_image_errors(container, size);
		check_string_errors(container, size);
		check_kind_errors(container, size);
		check_sha256_errors(container, size);
		build_cases();
		rc = write_cases(argv[2]);
		cnfatbin_buffer_free(container, size);
		return rc;
	}
	if (argc > 1)
		return open_file(argv[1]);

	container = build_container(&size, &members, &ptx_size);
	if (container == NULL) {
		printf("FAIL cannot build a container\n");
		return 1;
	}

	check_round_trip(container, size, members, ptx_size);
	check_short_input(container);
	check_header_errors(container, size);
	check_image_errors(container, size);
	check_string_errors(container, size);
	check_kind_errors(container, size);
	check_sha256_errors(container, size);
	check_kind_none(container, size);
	check_without_our_keys(container, size);

	build_cases();
	check_value_rules();
	check_writer_limits();
	check_error_table();

	cnfatbin_buffer_free(container, size);
	printf("%d passed, %d failed\n", passed, failures);
	return failures;
}
