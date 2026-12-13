/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sha256_test.c - the digest of the container (cnfatbin_sha256_hex).
 * "sha256_test LENGTH FILE" writes LENGTH bytes of a fixed pattern to FILE
 * and prints the digest of them, so the caller can compare it with
 * sha256(1); "sha256_test abc" and "sha256_test million" print the digests
 * of the FIPS 180-4 examples "abc" and a million letters a.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"

#define PATTERN_STEP 7
#define PATTERN_BASE 3
#define MILLION 1000000
#define SHA_EXIT_USAGE 2
#define SHA_EXIT_FAIL 1

int
main(int argc, char **argv)
{
	char hex[CNFATBIN_SHA256_HEX_MAX + 1];
	uint8_t *data;
	size_t length, i;
	FILE *file;

	if (argc == 2 && strcmp(argv[1], "abc") == 0) {
		cnfatbin_sha256_hex((const uint8_t *)"abc", 3, hex);
		puts(hex);
		return (0);
	}
	if (argc == 2 && strcmp(argv[1], "million") == 0) {
		data = malloc(MILLION);
		if (data == NULL)
			return (SHA_EXIT_FAIL);
		memset(data, 'a', MILLION);
		cnfatbin_sha256_hex(data, MILLION, hex);
		puts(hex);
		free(data);
		return (0);
	}
	if (argc != 3)
		return (SHA_EXIT_USAGE);
	length = (size_t)strtoul(argv[1], NULL, 10);
	data = malloc(length + 1);
	if (data == NULL)
		return (SHA_EXIT_FAIL);
	for (i = 0; i < length; i++)
		data[i] = (uint8_t)(i * PATTERN_STEP + PATTERN_BASE);
	file = fopen(argv[2], "w");
	if (file == NULL || (length > 0 && fwrite(data, 1, length, file) != length) ||
	    fclose(file) != 0)
		return (SHA_EXIT_FAIL);
	cnfatbin_sha256_hex(data, length, hex);
	puts(hex);
	free(data);
	return (0);
}
