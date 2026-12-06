/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_text.c - the English line of one device, and the text output.
 *
 * The line is built once, into the device, and the JSON writer prints the
 * same bytes: the JSON "english" field is the text line, always.
 *
 * The form of a line (the design, 6.4):
 *
 *	gpu0 (pci12:3:0:0): fake fa4e:1001 (Fake New) supported, \
 *		backend fake-a, firmware fw_x
 *	gpu1 (pci12:4:0:0): fake fa4e:1002 (Fake Old) refused: \
 *		generation gen1 is below the policy floor (rank 1 of 2); \
 *		next: use a device of a newer generation
 *
 * A warning is appended as "; warning: <code>", or "; warning: <code>,
 * <code>" when there is more than one.  A list of names joins them with
 * "+", and an empty list reads "none".
 *
 * Two things the line does not have in this release: the driver steps (the
 * plan is a later slice, so the line names the backend instead) and the
 * vendor name of a device no provider names (the core has no provider to
 * ask, so the line shows the numbers only).
 */
#include <sys/cdefs.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "gpudecide_internal.h"

/* Append to a buffer, and keep the count inside it. */
static void
addf(char *buf, size_t bufsz, size_t *n, const char *fmt, ...)
{
	va_list ap;
	int r;

	if (*n + 1 >= bufsz)
		return;
	va_start(ap, fmt);
	r = vsnprintf(buf + *n, bufsz - *n, fmt, ap);
	va_end(ap);
	if (r < 0)
		return;
	if ((size_t)r >= bufsz - *n)
		*n = bufsz - 1;
	else
		*n += (size_t)r;
}

/* Append a name to the line, when there is one. */
static void
add_name(char *buf, size_t bufsz, size_t *n, const char *name)
{
	if (name == NULL)
		return;
	addf(buf, bufsz, n, "%s ", name);
}

void
gpudecide_build_english(struct gpudecide_device *dev)
{
	char line[GPUDECIDE_ENGLISH_MAX];
	size_t n = 0;
	size_t i;

	line[0] = '\0';
	addf(line, sizeof(line), &n, "%s (%s): ", dev->label, dev->id.selector);
	add_name(line, sizeof(line), &n, dev->vendor);
	addf(line, sizeof(line), &n, "%04x:%04x ", (unsigned)dev->id.vendor,
	    (unsigned)dev->id.device);
	addf(line, sizeof(line), &n, "(%s) ", dev->name != NULL ? dev->name :
	    "unknown");
	addf(line, sizeof(line), &n, "%s", dev->decision);

	if (strcmp(dev->decision, GPUDECIDE_SUPPORTED) == 0) {
		addf(line, sizeof(line), &n, ", backend %s",
		    dev->backend != NULL ? dev->backend : "none");
		addf(line, sizeof(line), &n, ", firmware ");
		if (dev->nfirmware == 0) {
			addf(line, sizeof(line), &n, "none");
		} else {
			for (i = 0; i < dev->nfirmware; i++) {
				addf(line, sizeof(line), &n, "%s%s", i > 0 ? "+" :
				    "", dev->firmware[i].image != NULL ?
				    dev->firmware[i].image : "unknown");
			}
		}
	} else {
		addf(line, sizeof(line), &n, ": %s", dev->reason);
		addf(line, sizeof(line), &n, "; next: %s", dev->next);
	}

	if (dev->nwarnings > 0) {
		addf(line, sizeof(line), &n, "; warning: ");
		for (i = 0; i < dev->nwarnings; i++)
			addf(line, sizeof(line), &n, "%s%s", i > 0 ? ", " : "",
			    dev->warnings[i]);
	}

	memcpy(dev->english, line, sizeof(line));
	dev->english[sizeof(dev->english) - 1] = '\0';
}

int
gpudecide_write_text(const struct gpudecide_run *run, FILE *fp)
{
	size_t i;

	for (i = 0; i < run->ndevices; i++) {
		if (fprintf(fp, "%s\n", run->devices[i].english) < 0)
			return (-1);
	}
	if (ferror(fp))
		return (-1);
	return (0);
}
