/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_names.c - names and texts: errors, reasons, sources, capability flags.
 * The capability index is stable: new flags are appended, never reordered.
 */
#include <stddef.h>
#include <string.h>

#include "cn_names.h"
#include "nvrm_internal.h"

/*
 * The name and the text of every error code and of every reason, in the
 * shape of cn_names.h: one table, the error codes first and the reasons
 * after them.  The two kinds have their own number spaces, so a reason is
 * indexed by the number of error codes plus its own.  One table and not
 * two: two tables of the same shape are what the copy-paste detector finds.
 */
#define NVRM_NAME_REASONS	NVRM_E__COUNT

static const struct cn_name_entry names[NVRM_E__COUNT + NVRM_R__COUNT] = {
	/* the error codes */
	CN_NAME_ENTRY(NVRM_OK, "ok",
	    "success"),
	CN_NAME_ENTRY(NVRM_E_NOBACKEND, "no_backend",
	    "no usable backend"),
	CN_NAME_ENTRY(NVRM_E_OPEN, "open_failed",
	    "cannot open the control device"),
	CN_NAME_ENTRY(NVRM_E_VERSION, "version_mismatch",
	    "kernel module version mismatch"),
	CN_NAME_ENTRY(NVRM_E_IO, "rm_call_failed",
	    "an RM call failed"),
	CN_NAME_ENTRY(NVRM_E_NOMEM, "out_of_memory",
	    "out of memory"),
	CN_NAME_ENTRY(NVRM_E_INVAL, "invalid_argument",
	    "invalid argument"),
	CN_NAME_ENTRY(NVRM_E_NODEV, "no_gpu",
	    "no GPU attached"),
	CN_NAME_ENTRY(NVRM_E_CAPSICUM, "capsicum_limit_failed",
	    "cannot limit descriptors for capability mode"),
	CN_NAME_ENTRY(NVRM_E_RM, "rm_refused",
	    "the RM refused the call"),
	CN_NAME_ENTRY(NVRM_E_DENIED, "denied",
	    "not allowed for this client or mapping"),
	CN_NAME_ENTRY(NVRM_E_NOSLOT, "no_spare_descriptor",
	    "no spare descriptor is left"),
	CN_NAME_ENTRY(NVRM_E_RANGE, "range_unavailable",
	    "address or range not available"),
	CN_NAME_ENTRY(NVRM_E_NOTSUP, "not_supported",
	    "not supported by the backend"),
	CN_NAME_ENTRY(NVRM_E_BUSY, "busy",
	    "still in use"),
	CN_NAME_ENTRY(NVRM_E_TIMEOUT, "timeout",
	    "timed out"),
	CN_NAME_ENTRY(NVRM_E_LOST, "channel_lost",
	    "the channel is dead"),
	CN_NAME_ENTRY(NVRM_E_NOENT, "nothing_to_report",
	    "there is nothing to report"),
	CN_NAME_ENTRY(NVRM_E_AGAIN, "try_again",
	    "the module was busy or short of a resource: repeat the call"),
	/* the reasons */
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_NONE, "available",
	    "the value is available"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_NOT_QUERIED, "not_queried",
	    "the value was not queried"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_RM_FAILED, "rm_control_failed",
	    "the RM control returned an error"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_RM_UNSUPPORTED, "rm_not_supported",
	    "the RM reports the control is not supported on this GPU"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_OS_NOT_REPORTED, "os_not_reported",
	    "the OS layer does not report this value"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_FAMILY_UNKNOWN, "family_unknown",
	    "the GPU is not in the chip family table"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_INPUT_MISSING, "input_unavailable",
	    "a value this one is computed from is unavailable"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_NO_NUMA, "no_numa_node",
	    "the GPU is not attached to a NUMA node"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_BACKEND_NONE, "backend_does_not_provide",
	    "the backend does not provide this value"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_CLASS_ABSENT, "class_absent",
	    "the GPU does not list the class"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_OS_CALL_FAILED, "os_call_failed",
	    "the system call to the driver failed"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_VALUE_UNUSABLE, "value_unusable",
	    "the RM answered, but the answer failed a consistency check (it " "names another device, or exceeds what the library can count)"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_FAMILY_NO_CLASS, "family_has_no_class",
	    "the GPU family is known and has no class of this kind"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_VERSION_UNPARSED, "version_unparsed",
	    "the version string has no readable numeric scheme"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_VERSION_INCONSISTENT, "version_inconsistent",
	    "the kernel module version sysctls disagree with its version string"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_FAMILY_NO_VALUE, "family_has_no_value",
	    "the GPU family is known but has no value of this kind"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_NO_SAMPLE, "no_sample",
	    "the provider has no sample of this value yet"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_NO_CONTROL, "no_control",
	    "the provider has no control that reports this value"),
	CN_NAME_ENTRY(NVRM_NAME_REASONS + NVRM_R_SM_VERSION_UNKNOWN,
	    "sm_version_unknown",
	    "the SM version the RM answers is one of no chip of the architecture"),
};

const char *
nvrm_strerror(int error)
{
	if (!cn_name_code_valid(error, NVRM_E__COUNT))
		return ("unknown error");
	return (names[error].text);
}

const char *
nvrm_error_id(int error)
{
	if (!cn_name_code_valid(error, NVRM_E__COUNT))
		return ("unknown");
	return (names[error].id);
}

const char *
nvrm_reason_id(int reason)
{
	if (!cn_name_code_valid(reason, NVRM_R__COUNT))
		return ("unknown");
	return (names[NVRM_NAME_REASONS + reason].id);
}

const char *
nvrm_reason_text(int reason)
{
	if (!cn_name_code_valid(reason, NVRM_R__COUNT))
		return ("unknown reason");
	return (names[NVRM_NAME_REASONS + reason].text);
}

int
nvrm_reason_from_id(const char *id)
{
	int i;

	if (id == NULL)
		return (-1);
	for (i = 1; i < NVRM_R__COUNT; i++)
		if (strcmp(id, names[NVRM_NAME_REASONS + i].id) == 0)
			return (i);
	return (-1);
}

static const char *const source_names[NVRM_S__COUNT] = {
	[NVRM_S_RM] = "rm",
	[NVRM_S_OS] = "os",
	[NVRM_S_DERIVED] = "derived",
	[NVRM_S_FAMILY] = "family",
	[NVRM_S_BOARD] = "board",
	[NVRM_S_SM_VERSION] = "sm_version",
};

const char *
nvrm_source_name(int source)
{
	if (source < 0 || source >= NVRM_S__COUNT)
		return ("unknown");
	return (source_names[source]);
}

static const char *const cap_names[NVRM_NCAPS_ALL] = {
	"dmabuf_export",
	"ats",
	"self_hosted",
	"display_enabled",
	"soc",
	"coherent_gpu_memory",
	"os_device_wc_active",
	"semaphores",
	"events",
};

const char *
nvrm_cap_name(unsigned index)
{
	if (index >= NVRM_NCAPS_ALL)
		return (NULL);
	return (cap_names[index]);
}
