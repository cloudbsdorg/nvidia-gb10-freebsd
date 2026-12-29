/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-objdump.c - list the members of a cuda-native fatbin container.
 *
 * The container is LLVM's OffloadBinary format, version 2; see nvfatbin(5).
 * The file may be the container itself or an ELF object or executable that
 * carries one in its .nv_fatbin section, which is where clang puts it.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libelf.h>
#include <gelf.h>

#include "cncubin.h"
#include "cnfatbin.h"
#include "cntool.h"
#include "cuda-objdump-cubin.h"
#include "cuda-objdump-elf.h"

#define SCHEMA_NAME TOOL_NAME "/1"

/* Filled in by mksdk.sh from CUDA_NATIVE_VERSION in cuda.h. */
#define CUDA_NATIVE_VERSION_TEXT "@CUDA_NATIVE_VERSION@"
#define CUDA_NATIVE_VERSION_MAJOR @CUDA_NATIVE_VERSION_MAJOR@
#define CUDA_NATIVE_VERSION_MINOR @CUDA_NATIVE_VERSION_MINOR@
#define CUDA_NATIVE_VERSION_PATCH @CUDA_NATIVE_VERSION_PATCH@

static const char schema_text[] =
#include "schema.inc"
;

enum output_mode {
	MODE_TEXT,
	MODE_JSON,
	MODE_JSONL
};

static void
usage(void)
{
	printf("usage: %s [--json|--jsonl] FILE\n", TOOL_NAME);
	printf("       %s --extract INDEX OUTPUT FILE\n", TOOL_NAME);
	printf("       %s [--json|--jsonl] CUBIN\n", TOOL_NAME);
	printf("       %s --extract-ptx|--extract-code OUTPUT CUBIN\n",
	    TOOL_NAME);
	printf("       %s --schema\n", TOOL_NAME);
	printf("       %s --version [--json]\n", TOOL_NAME);
	printf("       %s -h|--help\n", TOOL_NAME);
}

/* Write one line and flush it; a closed pipe is a clean end. */
static void
flush_line(void)
{
	if (fflush(stdout) != 0) {
		if (errno == EPIPE)
			exit(0);
		cntool_fail(TOOL_NAME, 1, "cannot write output");
	}
}

static void
print_member_json(FILE *stream, const struct cnfatbin_member *member,
    size_t index)
{
	fprintf(stream, "{\"schema\":\"%s\",\"index\":%zu,\"kind\":\"%s\",",
	    SCHEMA_NAME, index, cnfatbin_image_kind_name(member->image_kind));
	fputs("\"arch\":", stream);
	cntool_json_escape(stream, member->arch);
	if (member->triple[0] != '\0') {
		fputs(",\"triple\":", stream);
		cntool_json_escape(stream, member->triple);
	}
	if (member->has_format) {
		fputs(",\"format\":", stream);
		cntool_json_escape(stream, member->format);
	}
	fprintf(stream, ",\"size\":%llu",
	    (unsigned long long)member->image_size);
	if (member->has_sha256) {
		fputs(",\"sha256\":", stream);
		cntool_json_escape(stream, member->sha256);
	}
	fputc('}', stream);
}

/* Is this the container itself? */
static int
looks_like_container(const uint8_t *data, size_t size)
{
	return cnfatbin_has_magic(data, size);
}

/* What the command line asked for. */
struct options {
	enum output_mode mode;
	const char *path;
	const char *extract_path;
	unsigned long extract_index;
	enum cubin_part part;
	const char *part_path;
	int have_extract;
	int have_json;
	int have_jsonl;
};

/*
 * The member index: a non-empty run of decimal digits that fits in an
 * unsigned long.  A sign, a space, a letter and a number too large are
 * all usage problems, and the diagnostic says what an index is.
 */
static unsigned long
parse_index(const char *text)
{
	unsigned long value;
	char *end = NULL;
	size_t i;

	if (text[0] == '\0')
		cntool_fail(TOOL_NAME, 2,
		    "member index must be a non-negative integer: %s", text);
	/* Time: O(digits).  Space: O(1). */
	for (i = 0; text[i] != '\0'; i++) {
		if (text[i] < '0' || text[i] > '9')
			cntool_fail(TOOL_NAME, 2,
			    "member index must be a non-negative integer: %s",
			    text);
	}
	errno = 0;
	value = strtoul(text, &end, 10);
	if (errno == ERANGE || end == text || *end != '\0')
		cntool_fail(TOOL_NAME, 2,
		    "member index must be a non-negative integer: %s", text);
	return value;
}

/* Say the version, in the form the caller asked for. */
static void
print_version(int argc, char **argv)
{
	if (argc > 2 && strcmp(argv[2], "--json") != 0) {
		if (argv[2][0] == '-')
			cntool_fail(TOOL_NAME, 2,
			    "unsupported option %s; see %s(1)", argv[2],
			    TOOL_NAME);
		cntool_fail(TOOL_NAME, 2, "unexpected argument %s; only --json "
		    "may follow --version", argv[2]);
	}
	if (argc == 3)
		printf("{\"schema\":\"%s\",\"tool\":\"%s\","
		    "\"version\":\"%s\",\"version_major\":%d,"
		    "\"version_minor\":%d,\"version_patch\":%d}\n",
		    SCHEMA_NAME, TOOL_NAME, CUDA_NATIVE_VERSION_TEXT,
		    CUDA_NATIVE_VERSION_MAJOR, CUDA_NATIVE_VERSION_MINOR,
		    CUDA_NATIVE_VERSION_PATCH);
	else
		printf("%s (cuda-native) %s\n", TOOL_NAME,
		    CUDA_NATIVE_VERSION_TEXT);
}

/* --extract-ptx or --extract-code, with its output file. */
static int
parse_part(struct options *options, int argc, char **argv, int argi)
{
	const char *arg = argv[argi];

	if (argi + 1 >= argc || options->part != CUBIN_PART_NONE)
		cntool_fail(TOOL_NAME, 2, "option requires one argument, "
		    "once: %s", arg);
	options->part = arg[10] == 'p' ? CUBIN_PART_PTX : CUBIN_PART_CODE;
	options->part_path = argv[argi + 1];
	return argi + 1;
}

/* The output options that cannot stand together are refused. */
static void
check_combinations(const struct options *options)
{
	/* The output modes cannot be combined: the last one would otherwise
	 * win, and a script that asked for JSON would get nothing. */
	if (options->have_json && options->have_jsonl)
		cntool_fail(TOOL_NAME, 2,
		    "choose only one output mode: --json and --jsonl cannot be "
		    "combined");
	if (options->part != CUBIN_PART_NONE && (options->have_json ||
	    options->have_jsonl || options->have_extract))
		cntool_fail(TOOL_NAME, 2, "--extract-ptx and --extract-code "
		    "cannot be combined with another output option");
	if (options->have_extract && (options->have_json ||
	    options->have_jsonl))
		cntool_fail(TOOL_NAME, 2, "--extract cannot be combined with %s",
		    options->have_json ? "--json" : "--jsonl");
	if (options->path == NULL)
		cntool_fail(TOOL_NAME, 2, "a file is required; use -h for usage");
}

/*
 * Read the command line.  Returns 0 when there is work to do and 1 when
 * the tool has already answered everything, as it does for --help.
 */
static int
parse_arguments(int argc, char **argv, struct options *options)
{
	int argi;

	/* Time: O(arguments).  Space: O(1). */
	for (argi = 1; argi < argc; argi++) {
		const char *arg = argv[argi];

		if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
			usage();
			return 1;
		}
		if (strcmp(arg, "--schema") == 0) {
			fputs(schema_text, stdout);
			return 1;
		}
		if (strcmp(arg, "--json") == 0) {
			options->have_json = 1;
			options->mode = MODE_JSON;
			continue;
		}
		if (strcmp(arg, "--jsonl") == 0) {
			options->have_jsonl = 1;
			options->mode = MODE_JSONL;
			continue;
		}
		if (strcmp(arg, "--extract") == 0) {
			if (argi + 2 >= argc)
				cntool_fail(TOOL_NAME, 2,
				    "option requires two arguments: %s", arg);
			if (options->have_extract)
				cntool_fail(TOOL_NAME, 2,
				    "--extract may be given only once");
			options->extract_index = parse_index(argv[argi + 1]);
			options->extract_path = argv[argi + 2];
			options->have_extract = 1;
			argi += 2;
			continue;
		}
		if (strcmp(arg, "--extract-ptx") == 0 ||
		    strcmp(arg, "--extract-code") == 0) {
			argi = parse_part(options, argc, argv, argi);
			continue;
		}
		if (arg[0] == '-' && arg[1] != '\0')
			cntool_fail(TOOL_NAME, 2,
			    "unsupported option %s; see %s(1)", arg, TOOL_NAME);
		if (options->path != NULL)
			cntool_fail(TOOL_NAME, 2,
			    "unexpected argument %s; only one file is read", arg);
		options->path = arg;
	}
	check_combinations(options);
	return 0;
}

/*
 * Load the container: the file itself when it is one, the .nv_fatbin
 * section of an ELF file when it is not.  The bytes stay owned by the
 * caller, which frees both *owned and *section.
 */
static void
load_container(const char *path, uint8_t **owned, uint8_t **section,
    const uint8_t **bytes, size_t *container_size, const char **source)
{
	size_t size = 0;
	size_t section_size;
	size_t offset = 0;
	enum cntool_read_result reason;
	enum fatbin_section_result rc;

	reason = cntool_read_file(path, owned, &size);
	if (reason != CNTOOL_READ_OK)
		cntool_fail(TOOL_NAME, 1, "cannot read %s: %s", path,
		    cntool_read_reason(reason));
	*bytes = *owned;
	*container_size = size;
	if (looks_like_container(*owned, size) ||
	    cncubin_has_magic(*owned, size))
		return;
	/* The file is not a container: the section is read from it.  The bytes
	 * we read stay ours until the file proves to be an ELF file, so that a
	 * file that is not one is still described by the bytes of *bytes. */
	section_size = 0;
	rc = read_fatbin_section(path, section, &section_size);
	if (rc == FATBIN_SECTION_MISSING)
		cntool_fail(TOOL_NAME, 1, "no %s section in %s", FATBIN_SECTION,
		    path);
	if (rc == FATBIN_SECTION_NOT_ELF) {
		/* Not an ELF file: let the reader say what is wrong with
		 * the bytes. */
		return;
	}
	free(*owned);
	*owned = NULL;
	size = section_size;
	*source = "section";
	/* The container is inside the section; it usually starts at its
	 * first byte. */
	/* Time: O(section size).  Space: O(1). */
	while (offset + 4 <= size &&
	    !looks_like_container(*section + offset, size - offset))
		offset++;
	if (offset + 4 > size)
		cntool_fail(TOOL_NAME, 1, "no cuda-native container in the %s "
		    "section of %s", FATBIN_SECTION, path);
	*bytes = *section + offset;
	*container_size = size - offset;
}

/* Write the image of one member to a file. */
static void
extract_member(unsigned long index, const char *out_path,
    const struct cnfatbin_container *container, const uint8_t *bytes)
{
	FILE *stream;

	if (index >= container->entries_count) {
		if (container->entries_count == 0)
			cntool_fail(TOOL_NAME, 1, "member index %lu is out of "
			    "range; the container has no members", index);
		cntool_fail(TOOL_NAME, 1, "member index %lu is out of range; "
		    "valid indexes are 0-%llu", index,
		    (unsigned long long)(container->entries_count - 1));
	}
	stream = fopen(out_path, "wb");
	if (stream == NULL)
		cntool_fail(TOOL_NAME, 1, "cannot create output: %s", out_path);
	if (container->members[index].image_size > 0 &&
	    fwrite(bytes + container->members[index].image_offset,
	    1, (size_t)container->members[index].image_size,
	    stream) != container->members[index].image_size) {
		fclose(stream);
		cntool_fail(TOOL_NAME, 1, "cannot write output: %s", out_path);
	}
	if (fclose(stream) != 0)
		cntool_fail(TOOL_NAME, 1, "cannot write output: %s", out_path);
}

/* The text listing: one line per member. */
static void
output_text(const char *path, const char *source,
    const struct cnfatbin_container *container)
{
	size_t i;

	/* The path and the metadata come from outside, so every byte that
	 * is not a character is shown as an escape: no raw control byte
	 * reaches the terminal, and one member stays one line. */
	cntool_write_text(stdout, path);
	printf(": %s, container version %u, %llu members\n", source,
	    container->version, (unsigned long long)container->entries_count);
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < (size_t)container->entries_count; i++) {
		const struct cnfatbin_member *m = &container->members[i];

		printf("[%zu] %s arch=", i,
		    cnfatbin_image_kind_name(m->image_kind));
		cntool_write_text(stdout, m->arch[0] != '\0' ? m->arch : "-");
		fputs(" format=", stdout);
		cntool_write_text(stdout, m->has_format ? m->format : "-");
		fprintf(stdout, " size=%llu sha256=",
		    (unsigned long long)m->image_size);
		cntool_write_text(stdout, m->has_sha256 ? m->sha256 : "-");
		fputc('\n', stdout);
	}
}

/* The head every JSON document starts with: the schema, the tool, the file. */
static void
print_json_head(const char *path)
{
	printf("{\"schema\":\"%s\",\"tool\":\"%s\",\"file\":", SCHEMA_NAME,
	    TOOL_NAME);
	cntool_json_escape(stdout, path);
}

/* The JSON document: one object with every member in it. */
static void
output_json(const char *path, const char *source,
    const struct cnfatbin_container *container)
{
	size_t i;

	print_json_head(path);
	printf(",\"source\":\"%s\",\"container_version\":%u,\"members\":[",
	    source, container->version);
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < (size_t)container->entries_count; i++) {
		if (i > 0)
			fputc(',', stdout);
		print_member_json(stdout, &container->members[i], i);
	}
	printf("]}\n");
	flush_line();
}

/* The JSON lines: a header line and one line per member. */
static void
output_jsonl(const char *path, const char *source,
    const struct cnfatbin_container *container)
{
	size_t i;

	print_json_head(path);
	printf(",\"source\":\"%s\",\"container_version\":%u,\"members\":%llu}\n",
	    source, container->version,
	    (unsigned long long)container->entries_count);
	flush_line();
	/* Time: O(members).  Space: O(1). */
	for (i = 0; i < (size_t)container->entries_count; i++) {
		print_member_json(stdout, &container->members[i], i);
		fputc('\n', stdout);
		flush_line();
	}
}

int
main(int argc, char **argv)
{
	struct options options;
	uint8_t *owned = NULL;
	uint8_t *section = NULL;
	const uint8_t *container_bytes = NULL;
	size_t container_size = 0;
	struct cnfatbin_container container;
	const char *source = "container";
	enum cnfatbin_error err;

	/* A closed pipe is a clean end, not a signal. */
	signal(SIGPIPE, SIG_IGN);

	if (argc > 1 && strcmp(argv[1], "--version") == 0) {
		print_version(argc, argv);
		return 0;
	}

	memset(&options, 0, sizeof(options));
	options.mode = MODE_TEXT;
	if (parse_arguments(argc, argv, &options))
		return 0;

	load_container(options.path, &owned, &section, &container_bytes,
	    &container_size, &source);
	if (cncubin_has_magic(container_bytes, container_size)) {
		if (options.have_extract)
			cntool_fail(TOOL_NAME, 2, "--extract takes a "
			    "container; a cubin has --extract-ptx and "
			    "--extract-code");
		cubin_dump(options.path, container_bytes, container_size,
		    options.mode == MODE_JSON ? CUBIN_OUTPUT_JSON :
		    options.mode == MODE_JSONL ? CUBIN_OUTPUT_JSONL :
		    CUBIN_OUTPUT_TEXT, options.part, options.part_path);
		free(owned);
		return 0;
	}
	if (options.part != CUBIN_PART_NONE)
		cntool_fail(TOOL_NAME, 2, "--extract-ptx and --extract-code "
		    "take a cuda-native cubin; %s is not one", options.path);

	err = cnfatbin_open(container_bytes, container_size, &container);
	if (err != CNFATBIN_OK)
		cntool_fail(TOOL_NAME, 1, "%s: %s", options.path,
		    cnfatbin_strerror(err));

	if (options.have_extract)
		extract_member(options.extract_index, options.extract_path,
		    &container, container_bytes);
	else
		switch (options.mode) {
		case MODE_TEXT:
			output_text(options.path, source, &container);
			break;
		case MODE_JSON:
			output_json(options.path, source, &container);
			break;
		case MODE_JSONL:
			output_jsonl(options.path, source, &container);
			break;
		}

	cnfatbin_close(&container);
	free(owned);
	free(section);
	return 0;
}
