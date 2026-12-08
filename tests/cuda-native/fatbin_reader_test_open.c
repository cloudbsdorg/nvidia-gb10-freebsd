/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_open.c - the file the caller names and what the reader makes of it
 */
/*
 * Open the file the caller named and say what the reader makes of it.
 */
static int
open_file(const char *path)
{
	struct cnfatbin_container opened;
	enum cnfatbin_error err;
	FILE *stream;
	uint8_t *data;
	long length;

	stream = fopen(path, "rb");
	if (stream == NULL) {
		fprintf(stderr, "cannot read %s\n", path);
		return 1;
	}
	if (fseek(stream, 0, SEEK_END) != 0) {
		fclose(stream);
		return 1;
	}
	length = ftell(stream);
	if (length < 0) {
		fclose(stream);
		return 1;
	}
	rewind(stream);
	data = malloc((size_t)length + 1);
	if (data == NULL) {
		fclose(stream);
		return 1;
	}
	/* Time: O(file size).  Space: O(file size). */
	if (length > 0 && fread(data, 1, (size_t)length, stream) !=
	    (size_t)length) {
		free(data);
		fclose(stream);
		return 1;
	}
	fclose(stream);
	err = cnfatbin_open(data, (size_t)length, &opened);
	if (err != CNFATBIN_OK) {
		printf("error=%s message=%s\n", cnfatbin_error_name(err),
		    cnfatbin_strerror(err));
		free(data);
		return 1;
	}
	printf("ok members=%llu version=%u\n",
	    (unsigned long long)opened.entries_count, opened.version);
	/* Time: O(members).  Space: O(1). */
	{
		size_t i;

		for (i = 0; i < (size_t)opened.entries_count; i++)
			printf("member %zu kind=%s arch=%s size=%llu\n", i,
			    cnfatbin_image_kind_name(opened.members[i].image_kind),
			    opened.members[i].arch,
			    (unsigned long long)opened.members[i].image_size);
	}
	cnfatbin_close(&opened);
	free(data);
	return 0;
}
