/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_internal.h - what the core, the parser and the two writers
 * share.  Not installed.
 */
#ifndef _GPUDECIDE_INTERNAL_H_
#define _GPUDECIDE_INTERNAL_H_

#include <sys/cdefs.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <gpudecide/gpudecide.h>

/* Allocation seam: the tests make the Nth allocation fail.  The library
 * itself allocates through calloc; the test build (GPUDECIDE_FAULT_INJECT)
 * allocates through the test's own calloc, which fails on demand. */
#ifdef GPUDECIDE_FAULT_INJECT
void	*gpudecide_test_calloc(size_t n, size_t sz);
#define GPUDECIDE_CALLOC(n, sz)	gpudecide_test_calloc((n), (sz))
FILE	*gpudecide_test_fdopen(int fd, const char *mode);
#define GPUDECIDE_FDOPEN(fd, mode)	gpudecide_test_fdopen((fd), (mode))
#else
#define GPUDECIDE_CALLOC(n, sz)	calloc((n), (sz))
#define GPUDECIDE_FDOPEN(fd, mode)	fdopen((fd), (mode))
#endif


/* The schema of the output (schema/gpu-decision-1.schema.json). */
#define GPUDECIDE_SCHEMA_ID	"gpu-decision/1"
#define GPUDECIDE_SCHEMA_VERSION "1.0"

/* The bounds of one run.  A run with more than this fails closed: the
 * decision is not made on a truncated list.  The test build lowers them (the
 * -D flags) so the paths that refuse an oversized run can be driven without a
 * hundred-device fixture. */
#ifndef GPUDECIDE_MAX_DEVICES
#define GPUDECIDE_MAX_DEVICES	256
#endif
#ifndef GPUDECIDE_MAX_PROVIDERS
#define GPUDECIDE_MAX_PROVIDERS	64
#endif
#define GPUDECIDE_MAX_WARNINGS	32

/* The longest word of a pciconf(8) line the parser accepts.  A word
 * longer than this is an error, never a truncation. */
#define GPUDECIDE_TOKEN_MAX	64

/* A version object of the output: a string, its parts and a suffix. */
struct gpudecide_ver {
	char string[DEV_VERSION_MAX];
	uint32_t major, minor, patch;
	char suffix[DEV_VERSION_MAX];
	int available;
	const char *reason;
};

/* Parse a version string into its parts.  A string that does not start
 * with a number is unavailable, with a reason. */
void gpudecide_ver_parse(struct gpudecide_ver *, const char *);

/* Copy a provider's version into a version object of the output. */
void gpudecide_ver_from_dev(struct gpudecide_ver *, const struct dev_version *);

/* Write a version object as JSON. */
void gpudecide_json_ver(FILE *, const struct gpudecide_ver *);

/* Write a JSON string, quotes included. */
void gpudecide_json_str(FILE *, const char *);

/* Fill the host facts: the architecture comes from the caller, the rest
 * from uname(2). */
void gpudecide_host(struct gpudecide_host *, const char *arch);

/* Build the English line of one device.  The line is stored in the device,
 * so the text output and the JSON "english" field are the same bytes. */
void gpudecide_build_english(struct gpudecide_device *);

/* Parse one line of pciconf(8) output.  Returns 0 when the line holds a
 * display device, 1 when it holds none (a blank line, or a device of
 * another class), and -1 when the line is malformed: the message says
 * why. */
int gpudecide_parse_line(const char *, struct dev_id *, char *, size_t);

#endif /* _GPUDECIDE_INTERNAL_H_ */
