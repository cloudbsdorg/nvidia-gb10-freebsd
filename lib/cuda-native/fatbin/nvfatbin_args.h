/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvfatbin_args.h - what nvfatbin.c and nvfatbin_args.c share: the name the
 * program was invoked as, one parsed --image3 argument, and the two
 * argument checks that file holds (UTF-8 validation and the parse of an
 * --image3 specification).
 */
#ifndef NVFATBIN_ARGS_H
#define NVFATBIN_ARGS_H

/* The name the program was invoked as: the name of every diagnostic. */
extern const char *program_name;

/* One --image3 argument, parsed but not yet read. */
struct image_spec {
	int kind;			/* CNFATBIN_KIND_PTX or _CUBIN */
	unsigned int sm;
	char suffix;			/* 'a', 'f' or 0 */
	char *file;
};


/* Refuse an argument that holds a control byte or is not UTF-8: exit 2. */
void validate_argument(const char *s, const char *what);

/* Parse one --image3 argument: kind=KIND,sm=SM,file=INPUT. */
void parse_image(const char *spec, struct image_spec *image);

#endif /* NVFATBIN_ARGS_H */
