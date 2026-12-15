/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_probe_args.h - the number parser of the command lines of the probes
 * (cuda_launch_probe, cuda_stream_vmm_probe): a plain decimal number in a
 * range, nothing else.  Included after <errno.h> and <stdlib.h>.
 */
#ifndef CUDA_PROBE_ARGS_H_
#define CUDA_PROBE_ARGS_H_

/* 0 and *out set when s is a decimal number from lo to hi, -1 otherwise. */
static int
parse_uint(const char *s, unsigned lo, unsigned hi, unsigned *out)
{
	char *end;
	unsigned long v;

	if (*s == '\0')
		return (-1);
	errno = 0;
	v = strtoul(s, &end, 10);
	if (errno != 0 || *end != '\0' || v < lo || v > hi)
		return (-1);
	*out = (unsigned)v;
	return (0);
}

#endif /* CUDA_PROBE_ARGS_H_ */
