/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvfatbin_args.h - what nvfatbin.c and nvfatbin_args.c share: the name the
 * program was invoked as, one parsed image argument, and the argument
 * checks that file holds (UTF-8 validation and the parse of an image
 * specification in either of its forms).
 */
#ifndef NVFATBIN_ARGS_H
#define NVFATBIN_ARGS_H

/* The name the program was invoked as: the name of every diagnostic. */
extern const char *program_name;

/*
 * The two forms of an image argument, each followed by '=' and its
 * specification: clang 23 writes --image3 and clang 21 writes --image.
 */
#define IMAGE3_OPTION	"--image3"
#define IMAGE_OPTION	"--image"

/* The last field of either form: the input file, to the end. */
#define IMAGE_FIELD_FILE	"file="

/* One image argument, parsed but not yet read. */
struct image_spec {
	int kind;			/* CNFATBIN_KIND_PTX or _CUBIN */
	unsigned int sm;
	char suffix;			/* 'a', 'f' or 0 */
	char *file;
};


/* Refuse an argument that holds a control byte or is not UTF-8: exit 2. */
void validate_argument(const char *s, const char *what);

/* Parse one --image3 specification: kind=KIND,sm=SM,file=INPUT. */
void parse_image3(const char *spec, struct image_spec *image);

/* Parse one --image specification: profile=sm_SM|compute_SM,file=INPUT. */
void parse_image(const char *spec, struct image_spec *image);

#endif /* NVFATBIN_ARGS_H */
