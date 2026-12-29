/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvfatbin.c - the cuda-native nvfatbin tool, installed as nvfatbin and as
 * its fatbinary alias.  It is the tool clang's CUDA driver runs to collect
 * device images, and it writes one container per invocation.
 *
 * The container is LLVM's OffloadBinary format, version 2; see nvfatbin(5).
 * The command line, the diagnostics and the exit statuses are the ones the
 * shell stub used, so clang behaves exactly as before.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cncubin.h"
#include "cnfatbin.h"
#include "cntool.h"
#include "nvfatbin_args.h"

/* Filled in by mksdk.sh from CUDA_NATIVE_VERSION in cuda.h. */
#define CUDA_NATIVE_VERSION_TEXT "@CUDA_NATIVE_VERSION@"
#define CUDA_NATIVE_VERSION_MAJOR @CUDA_NATIVE_VERSION_MAJOR@
#define CUDA_NATIVE_VERSION_MINOR @CUDA_NATIVE_VERSION_MINOR@
#define CUDA_NATIVE_VERSION_PATCH @CUDA_NATIVE_VERSION_PATCH@

/* The canonical name of the tool: the one the JSON and the trace records
 * carry. */
#define TOOL_NAME "nvfatbin"

/*
 * The name the program was invoked as.  It is the basename of argv[0], and
 * it is the name in the usage line and in every diagnostic: a user who runs
 * fatbinary reads fatbinary, not nvfatbin.
 */
const char *program_name = TOOL_NAME;

/* The basename of the path the program was invoked with. */
static const char *
invoked_name(const char *argv0)
{
	const char *slash;

	if (argv0 == NULL || *argv0 == '\0')
		return TOOL_NAME;
	slash = strrchr(argv0, '/');
	return slash != NULL ? slash + 1 : argv0;
}
static void
usage(void)
{
	printf("usage: %s [-64] [-g] --create FILE\n", program_name);
	printf("       %s --image3=kind=elf|ptx,sm=NNN,file=INPUT [...]\n",
	    program_name);
	printf("       %s --image=profile=sm_NNN|compute_NNN,file=INPUT [...]\n",
	    program_name);
	printf("       %s --version [--json]\n", program_name);
	printf("       %s -h|--help\n", program_name);
}

/* A usage or argument problem: exit status 2. */
static void
unsupported_option(const char *option)
{
	cntool_fail(program_name, 2, "unsupported option %s; not supported by the "
	    "cuda-native stub; see nvfatbin(1); use -h for usage", option);
}

static void
unexpected_argument(const char *argument, const char *guidance)
{
	cntool_fail(program_name, 2, "unexpected argument %s; %s", argument, guidance);
}


static void
show_version(int as_json)
{
	if (as_json) {
		printf("{\"tool\":\"%s\",\"version\":\"%s\",\"version_major\":%d,"
		    "\"version_minor\":%d,\"version_patch\":%d,\"stub\":true,"
		    "\"track\":\"2427\"}\n", TOOL_NAME, CUDA_NATIVE_VERSION_TEXT,
		    CUDA_NATIVE_VERSION_MAJOR, CUDA_NATIVE_VERSION_MINOR,
		    CUDA_NATIVE_VERSION_PATCH);
	} else
		printf("%s (cuda-native) %s stub\n", program_name,
		    CUDA_NATIVE_VERSION_TEXT);
}


/* The trace file, or NULL when tracing is off. */
static const char *
trace_path(void)
{
	const char *value = getenv("CUDA_NATIVE_TRACE");

	if (value != NULL && *value != '\0')
		return value;
	value = getenv("CUDA_NATIVE_TOOL_TRACE");
	if (value != NULL && *value != '\0')
		return value;
	return NULL;
}

static void
write_trace(const char *create, const struct image_spec *images, size_t count)
{
	const char *path = trace_path();
	FILE *stream;
	size_t i;

	if (path == NULL)
		return;
	stream = fopen(path, "a");
	if (stream == NULL)
		cntool_fail(program_name, 1, "cannot append trace: %s", path);
	fputs("{\"tool\":\"nvfatbin\",\"schema\":1,\"output\":", stream);
	cntool_json_escape(stream, create);
	fputs(",\"images\":[", stream);
	/* Time: O(images).  Space: O(1). */
	for (i = 0; i < count; i++) {
		if (i > 0)
			fputc(',', stream);
		fputs("{\"kind\":", stream);
		cntool_json_escape(stream,
		    images[i].kind == CNFATBIN_KIND_PTX ? "ptx" : "elf");
		fprintf(stream, ",\"sm\":%u", images[i].sm);
		/* The architecture of the image, with its suffix: the same
		 * name the container records. */
		fputs(",\"arch\":\"sm_", stream);
		fprintf(stream, "%u", images[i].sm);
		if (images[i].suffix == 'a' || images[i].suffix == 'f')
			fputc(images[i].suffix, stream);
		fputc('"', stream);
		fputs(",\"file\":", stream);
		cntool_json_escape(stream, images[i].file);
		fputc('}', stream);
	}
	fputs("],\"stub\":true}\n", stream);
	if (fclose(stream) != 0)
		cntool_fail(program_name, 1, "cannot append trace: %s", path);
}

/* The parser of one form of image argument. */
typedef void image_parser_fn(const char *spec, struct image_spec *image);

/* The image options and their parsers, in the order they are tried. */
static const struct image_option {
	const char *name;
	image_parser_fn *parse;
} image_options[] = {
	{ .name = IMAGE3_OPTION, .parse = parse_image3 },
	{ .name = IMAGE_OPTION, .parse = parse_image },
};

/*
 * The parser for an argument that is NAME=SPEC for one of the image
 * options, with *spec set to SPEC, or NULL when it is not one of them.
 */
static image_parser_fn *
image_parser(const char *arg, const char **spec)
{
	size_t i;

	/* Time: O(image options).  Space: O(1). */
	for (i = 0; i < sizeof(image_options) / sizeof(image_options[0]); i++) {
		size_t length = strlen(image_options[i].name);

		if (strncmp(arg, image_options[i].name, length) == 0 &&
		    arg[length] == '=') {
			*spec = arg + length + 1;
			return image_options[i].parse;
		}
	}
	return NULL;
}

/* What the command line asked for. */
struct nvfatbin_options {
	struct image_spec *images;
	size_t count;
	char *create;
};

/*
 * Read the command line.  Returns 0 when there is work to do and 1 when
 * the tool has already answered, as it does for --help.
 */
static int
parse_arguments(int argc, char **argv, struct nvfatbin_options *options)
{
	int argi;

	/* Time: O(arguments).  Space: O(arguments). */
	for (argi = 1; argi < argc; argi++) {
		const char *arg = argv[argi];
		const char *spec;
		image_parser_fn *parse;

		if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
			usage();
			return 1;
		}
		if (strcmp(arg, "-64") == 0 || strcmp(arg, "-g") == 0)
			continue;
		if (strcmp(arg, "--create") == 0) {
			if (argi + 1 >= argc)
				cntool_fail(program_name, 2,
				    "option requires an argument: %s", arg);
			free(options->create);
			options->create = strdup(argv[++argi]);
			if (options->create == NULL)
				cntool_fail(program_name, 1, "host memory exhausted");
			continue;
		}
		if (strncmp(arg, "--create=", 9) == 0) {
			free(options->create);
			options->create = strdup(arg + 9);
			if (options->create == NULL)
				cntool_fail(program_name, 1, "host memory exhausted");
			continue;
		}
		parse = image_parser(arg, &spec);
		if (parse != NULL) {
			struct image_spec *grown;

			validate_argument(arg, "image specifications");
			grown = realloc(options->images,
			    (options->count + 1) * sizeof(*options->images));
			if (grown == NULL)
				cntool_fail(program_name, 1, "host memory exhausted");
			options->images = grown;
			memset(&options->images[options->count], 0,
			    sizeof(options->images[options->count]));
			parse(spec, &options->images[options->count]);
			options->count++;
			continue;
		}
		if (arg[0] == '-')
			unsupported_option(arg);
		unexpected_argument(arg, "images are given with " IMAGE3_OPTION
		    "= or " IMAGE_OPTION "=");
	}
	return 0;
}

/* The output must not be a directory. */
static void
check_output_path(const char *create)
{
	struct stat st;

	if (stat(create, &st) == 0 && S_ISDIR(st.st_mode))
		cntool_fail(program_name, 1, "output is a directory: %s", create);
}

/* The directory the output goes in must exist. */
static void
check_output_directory(const char *create)
{
	char *parent = strdup(create);
	char *slash;
	struct stat st;

	if (parent == NULL)
		cntool_fail(program_name, 1, "host memory exhausted");
	slash = strrchr(parent, '/');
	if (slash == NULL) {
		free(parent);
		parent = strdup(".");
		if (parent == NULL)
			cntool_fail(program_name, 1, "host memory exhausted");
	} else if (slash == parent)
		parent[1] = '\0';
	else
		*slash = '\0';
	if (stat(parent, &st) != 0 || !S_ISDIR(st.st_mode))
		cntool_fail(program_name, 1, "output directory does not exist: %s",
		    parent);
	free(parent);
}

/*
 * Read every image and remember what the writer needs to know about it.
 */
static void
load_images(struct image_spec *images, size_t count, uint8_t **payloads,
    struct cnfatbin_input *inputs)
{
	size_t i;

	/* Time: O(images).  Space: O(total image bytes). */
	for (i = 0; i < count; i++) {
		size_t size = 0;
		uint8_t *data = NULL;
		enum cntool_read_result reason;

		reason = cntool_read_file(images[i].file, &data, &size);
		if (reason != CNTOOL_READ_OK)
			cntool_fail(program_name, 1, "cannot read %s: %s",
			    images[i].file, cntool_read_reason(reason));
		if (images[i].kind == CNFATBIN_KIND_CUBIN) {
			static const char magic[] = CNFATBIN_CUBIN_MAGIC;
			size_t magic_len = sizeof(magic) - 1;
			struct cncubin_info cubin_info;
			int legacy = size >= magic_len &&
			    memcmp(data, magic, magic_len) == 0;

			/* A cubin of version 2 is checked whole; the
			 * placeholder of version 1 only by its magic. */
			enum cncubin_error cubin_err = CNCUBIN_E_MAGIC;
			char sfx[2] = { images[i].suffix, 0 };

			if (!legacy)
				cubin_err = cncubin_open(data, size,
				    &cubin_info);
			if (!legacy && cubin_err != CNCUBIN_OK) {
				free(data);
				cntool_fail(program_name, 1,
				    "not a cuda-native cubin: %s: %s; build it "
				    "again with ptxas", images[i].file,
				    cncubin_strerror(cubin_err));
			}
			if (!legacy && (cubin_info.sm != images[i].sm ||
			    cubin_info.suffix != images[i].suffix)) {
				free(data);
				cntool_fail(program_name, 1, "the cubin %s is "
				    "for %s but its image says sm=%u%s: the "
				    "image and the cubin must name the same "
				    "architecture", images[i].file,
				    cubin_info.arch, images[i].sm,
				    sfx);
			}
		}
		payloads[i] = data;
		inputs[i].kind = images[i].kind;
		inputs[i].sm = images[i].sm;
		inputs[i].suffix = images[i].suffix;
		inputs[i].data = data;
		inputs[i].size = size;
	}
}

/*
 * The output is built privately in its directory and renamed into place,
 * so a failed run leaves nothing behind.
 */
static void
write_container_file(const char *create, const uint8_t *container,
    size_t container_size)
{
	char *temporary = NULL;
	size_t namelen = strlen(create) + 32;
	int fd;

	temporary = malloc(namelen);
	if (temporary == NULL)
		cntool_fail(program_name, 1, "host memory exhausted");
	snprintf(temporary, namelen, "%s.nvfatbin.XXXXXX", create);
	fd = mkstemp(temporary);
	if (fd < 0)
		cntool_fail(program_name, 1, "cannot create output: %s", create);
	/* Time: O(container size).  Space: O(1). */
	{
		size_t written = 0;

		while (written < container_size) {
			ssize_t n = write(fd, container + written,
			    container_size - written);

			if (n < 0) {
				if (errno == EINTR)
					continue;
				close(fd);
				unlink(temporary);
				cntool_fail(program_name, 1,
				    "cannot write output: %s", create);
			}
			written += (size_t)n;
		}
	}
	if (fchmod(fd, 0644) != 0) {
		close(fd);
		unlink(temporary);
		cntool_fail(program_name, 1, "cannot set output permissions: %s",
		    create);
	}
	if (close(fd) != 0) {
		unlink(temporary);
		cntool_fail(program_name, 1, "cannot write output: %s", create);
	}
	if (rename(temporary, create) != 0) {
		unlink(temporary);
		cntool_fail(program_name, 1, "cannot write output: %s", create);
	}
	free(temporary);
}

/* Give back everything the images took. */
static void
free_images(struct image_spec *images, size_t count, uint8_t **payloads)
{
	size_t i;

	/* Time: O(images).  Space: O(1). */
	for (i = 0; i < count; i++) {
		free(payloads[i]);
		free(images[i].file);
	}
	free(payloads);
	free(images);
}

int
main(int argc, char **argv)
{
	struct nvfatbin_options options;
	struct cnfatbin_input *inputs = NULL;
	uint8_t **payloads = NULL;
	uint8_t *container = NULL;
	size_t container_size = 0;
	enum cnfatbin_error err;

	if (argc > 1 && strcmp(argv[1], "--version") == 0) {
		if (argc == 3 && strcmp(argv[2], "--json") == 0) {
			show_version(1);
			return 0;
		}
		if (argc > 2) {
			if (argv[2][0] == '-')
				unsupported_option(argv[2]);
			unexpected_argument(argv[2],
			    "only --json may follow --version");
		}
		show_version(0);
		return 0;
	}

	program_name = invoked_name(argv[0]);
	memset(&options, 0, sizeof(options));
	if (parse_arguments(argc, argv, &options))
		return 0;

	if (options.create == NULL)
		cntool_fail(program_name, 2, "--create is required");
	if (options.count == 0)
		cntool_fail(program_name, 2, "at least one " IMAGE3_OPTION " or "
		    IMAGE_OPTION " is required");
	validate_argument(options.create, "the output path");
	check_output_path(options.create);
	check_output_directory(options.create);

	payloads = calloc(options.count, sizeof(*payloads));
	inputs = calloc(options.count, sizeof(*inputs));
	if (payloads == NULL || inputs == NULL)
		cntool_fail(program_name, 1, "host memory exhausted");

	load_images(options.images, options.count, payloads, inputs);

	err = cnfatbin_write(inputs, options.count, &container, &container_size);
	if (err != CNFATBIN_OK)
		cntool_fail(program_name, 1, "%s", cnfatbin_strerror(err));

	write_container_file(options.create, container, container_size);

	write_trace(options.create, options.images, options.count);

	free_images(options.images, options.count, payloads);
	free(inputs);
	free(options.create);
	cnfatbin_buffer_free(container, container_size);
	return 0;
}
