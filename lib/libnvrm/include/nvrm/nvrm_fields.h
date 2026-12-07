/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fields.h - libnvrm: the names of the codes, the member descriptors of
 *   the device information and the JSON output of nvrm-info.
 */
#ifndef _NVRM_FIELDS_H_
#define _NVRM_FIELDS_H_

#include <sys/cdefs.h>
#include <stdio.h>

#include <nvrm/nvrm_device.h>

__BEGIN_DECLS
const char	*nvrm_strerror(int error);
const char	*nvrm_error_id(int error);	/* stable machine id */
const char	*nvrm_reason_id(int reason);
const char	*nvrm_reason_text(int reason);
int		nvrm_reason_from_id(const char *id);
const char	*nvrm_source_name(int source);
/* Capability flag name for a stable index, NULL when out of range. */
const char	*nvrm_cap_name(unsigned index);	/* below NVRM_NCAPS_ALL */
/* The member descriptors; NULL when index is out of range. */
unsigned	nvrm_info_nfields(void);
const nvrm_field *nvrm_info_field(unsigned index);

/* JSON (schema nvrm-info/1).  Each returns 0, or -1 when the stream failed. */
int		nvrm_json_document(const nvrm_ctx *ctx, FILE *fp);
int		nvrm_json_header(const nvrm_ctx *ctx, FILE *fp);
int		nvrm_json_device(const nvrm_device *dev, FILE *fp);
int		nvrm_json_end(unsigned count, FILE *fp);
int		nvrm_json_error(const char *code, const char *message, FILE *fp);
/* The schema, generated from the same definition as the emitter. */
int		nvrm_json_schema(FILE *fp);
__END_DECLS

#endif /* _NVRM_FIELDS_H_ */
