/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

struct sysctl_ctx_list nvc_sysctl;

struct ncp_mode_req nvc_mode_request;

static char nvc_mode[NVC_MODE_SIZE] = "auto";

char nvc_version[] = NCP_VERSION_STRING;

uint32_t nvc_version_major = NCP_VERSION_MAJOR;

uint32_t nvc_version_minor = NCP_VERSION_MINOR;

uint32_t nvc_version_patch = NCP_VERSION_PATCH;

enum ncp_enable nvc_enable = NCP_ENABLE_ON;

static char nvc_enable_text[NCP_ENABLE_TEXT_SIZE] = "on";

/* Accepted words of the knobs, published as <knob>_values. */
static const char nvc_enable_values[] = NCP_ENABLE_VALUES;

static const char nvc_mode_values[] =
    "auto native firmware or <width>x<height>, each 1 to "
    __XSTRING(NCP_MODE_DIMENSION_MAX);

int
nvc_sysctl_init(void)
{
	struct sysctl_oid *node;

	sysctl_ctx_init(&nvc_sysctl);
	node = SYSCTL_ADD_NODE(&nvc_sysctl, SYSCTL_STATIC_CHILDREN(_hw), OID_AUTO,
	    "nvidia_console", CTLFLAG_RD | CTLFLAG_MPSAFE, NULL,
	    "NVIDIA console provider");
	if (node == NULL)
		return (ENOMEM);
	SYSCTL_ADD_STRING(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO, "version",
	    CTLFLAG_RD | CTLFLAG_MPSAFE, nvc_version, sizeof(nvc_version),
	    "module version");
	SYSCTL_ADD_U32(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO,
	    "version_major", CTLFLAG_RD | CTLFLAG_MPSAFE, &nvc_version_major, 0,
	    "module major version");
	SYSCTL_ADD_U32(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO,
	    "version_minor", CTLFLAG_RD | CTLFLAG_MPSAFE, &nvc_version_minor, 0,
	    "module minor version");
	SYSCTL_ADD_U32(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO,
	    "version_patch", CTLFLAG_RD | CTLFLAG_MPSAFE, &nvc_version_patch, 0,
	    "module patch version");
	SYSCTL_ADD_INT(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO, "gpus",
	    CTLFLAG_RD | CTLFLAG_MPSAFE, &nvc_lit_gpus, 0,
	    "GPUs with at least one lit output");
	SYSCTL_ADD_STRING(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO, "enable",
	    CTLFLAG_RDTUN | CTLFLAG_NOFETCH | CTLFLAG_MPSAFE, nvc_enable_text,
	    sizeof(nvc_enable_text), "provider enabled at load (off or on)");
	SYSCTL_ADD_STRING(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO,
	    "enable_values", CTLFLAG_RD | CTLFLAG_MPSAFE,
	    __DECONST(char *, nvc_enable_values), 0,
	    "accepted values of enable");
	SYSCTL_ADD_STRING(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO, "mode",
	    CTLFLAG_RDTUN | CTLFLAG_NOFETCH | CTLFLAG_MPSAFE, nvc_mode, sizeof(nvc_mode),
	    "mode selection policy at load");
	SYSCTL_ADD_STRING(&nvc_sysctl, SYSCTL_CHILDREN(node), OID_AUTO,
	    "mode_values", CTLFLAG_RD | CTLFLAG_MPSAFE,
	    __DECONST(char *, nvc_mode_values), 0, "accepted values of mode");
	return (0);
}

/* Reads and validates the loader tunables; a bad value falls back, loudly. */
void
nvc_load_tunables(void)
{

	strlcpy(nvc_mode, "auto", sizeof(nvc_mode));
	strlcpy(nvc_enable_text, "on", sizeof(nvc_enable_text));
	TUNABLE_STR_FETCH("hw.nvidia_console.enable", nvc_enable_text,
	    sizeof(nvc_enable_text));
	if (ncp_parse_enable(nvc_enable_text, &nvc_enable) != 0) {
		printf("nvidia_console: invalid hw.nvidia_console.enable "
		    "\"%s\" (accepted: %s); the provider stays off until it "
		    "is set to on\n", nvc_enable_text, nvc_enable_values);
		strlcpy(nvc_enable_text, "off", sizeof(nvc_enable_text));
		nvc_enable = NCP_ENABLE_OFF;
	}
	TUNABLE_STR_FETCH("hw.nvidia_console.mode", nvc_mode, sizeof(nvc_mode));
	if (ncp_parse_mode(nvc_mode, &nvc_mode_request) != 0) {
		printf("nvidia_console: invalid hw.nvidia_console.mode \"%s\" "
		    "(accepted: %s); using auto\n", nvc_mode, nvc_mode_values);
		strlcpy(nvc_mode, "auto", sizeof(nvc_mode));
		(void)ncp_parse_mode(nvc_mode, &nvc_mode_request);
	}
}
