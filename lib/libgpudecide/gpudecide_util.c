/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_util.c - the small shared pieces: versions as numbers, and the
 * host facts.
 *
 * A version is a string and its parts.  A string that is not a number, or
 * one that does not fit the buffer, is unavailable with a reason: the
 * parser never truncates a version.
 */
#include <sys/cdefs.h>
#include <sys/utsname.h>

#include <stdlib.h>
#include <string.h>

#include "gpudecide_internal.h"

void
gpudecide_ver_parse(struct gpudecide_ver *v, const char *s)
{
	const char *p = s;
	char *end;
	unsigned long major, minor, patch;

	memset(v, 0, sizeof(*v));
	if (s == NULL || *s == '\0') {
		v->available = 0;
		v->reason = "there is no version";
		return;
	}
	if (strlen(s) >= sizeof(v->string)) {
		v->available = 0;
		v->reason = "the version string is longer than the buffer";
		return;
	}
	snprintf(v->string, sizeof(v->string), "%s", s);

	major = strtoul(p, &end, 10);
	if (end == p) {
		v->available = 0;
		v->reason = "the version does not start with a number";
		return;
	}
	p = end;
	minor = 0;
	patch = 0;
	if (*p == '.') {
		p++;
		minor = strtoul(p, &end, 10);
		if (end == p) {
			v->available = 0;
			v->reason = "the version is not a number";
			return;
		}
		p = end;
		if (*p == '.') {
			p++;
			patch = strtoul(p, &end, 10);
			if (end == p) {
				v->available = 0;
				v->reason = "the version is not a number";
				return;
			}
			p = end;
		}
	}
	/* What is left is the suffix: a defined string part of the version
	 * sentence, never parsed for comparison.  The dash or the dot that
	 * joins it to the numbers is not part of the suffix. */
	if (*p == '-' || *p == '.')
		p++;
	if (*p != '\0')
		snprintf(v->suffix, sizeof(v->suffix), "%s", p);

	v->major = (uint32_t)major;
	v->minor = (uint32_t)minor;
	v->patch = (uint32_t)patch;
	v->available = 1;
}

void
gpudecide_ver_from_dev(struct gpudecide_ver *v, const struct dev_version *d)
{
	memset(v, 0, sizeof(*v));
	if (!d->available) {
		v->available = 0;
		v->reason = d->reason != NULL ? d->reason :
		    "the version could not be read";
		return;
	}
	if (strlen(d->string) >= sizeof(v->string)) {
		v->available = 0;
		v->reason = "the version string is longer than the buffer";
		return;
	}
	snprintf(v->string, sizeof(v->string), "%s", d->string);
	v->major = d->major;
	v->minor = d->minor;
	v->patch = d->patch;
	v->available = 1;
}

void
gpudecide_host(struct gpudecide_host *host, const char *arch)
{
	struct utsname un;

	memset(host, 0, sizeof(*host));
	snprintf(host->arch, sizeof(host->arch), "%s", arch);
	if (uname(&un) == 0) {
		snprintf(host->os, sizeof(host->os), "%s", un.sysname);
		snprintf(host->os_release, sizeof(host->os_release), "%s",
		    un.release);
	} else {
		snprintf(host->os, sizeof(host->os), "%s", "unknown");
		snprintf(host->os_release, sizeof(host->os_release), "%s",
		    "unknown");
	}
}
