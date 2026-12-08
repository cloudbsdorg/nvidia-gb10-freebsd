/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_rm_k.h - the helpers and the main function of scripted_rm.  Included by scripted_rm.h, in order; not a file of its own.
 */

static int
k_sysctl(const char *name, void *old, size_t *len)
{
	int rc;

	if (strncmp(name, "dev.", sizeof("dev.") - 1) == 0)
		return (k_sysctl_dev(name, old, len));

	if (strcmp(name, "hw.nvidia.version") == 0)
		return (k_sysctl_banner(old, len));
	if (strncmp(name, "hw.nvidia.version_", 18) == 0) {
		rc = k_sysctl_version_part(name, old, len);
		if (rc != K_SYSCTL_OTHER)
			return (rc);
	} else if (strcmp(name, "hw.nvidia.altra_device_wc_active") == 0) {
		return (k_sysctl_wc(old, len));
	} else if (strcmp(name, "hw.dcache.line_size") == 0 ||
	    strcmp(name, "hw.icache.line_size") == 0) {
		return (k_sysctl_cache_line(old, len));
	}
	bad("unexpected sysctl");
	return (-1);
}

static int
inst(NvHandle h, NvHandle *list, int n)
{
	int i;

	for (i = 0; i < n; i++)
		if (list[i] == h)
			return (i);
	return (-1);
}
