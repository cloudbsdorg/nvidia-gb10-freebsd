/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_json.h - the JSON document of the display listing, and its schema.
 *   A program that writes the listing itself (nvkms-info(8) does) uses these
 *   writers, so the document and the schema are written from one place.
 */
#ifndef _NVKMS_NVKMS_JSON_H_
#define _NVKMS_NVKMS_JSON_H_

#include <stdio.h>

#include <nvkms/nvkms.h>

__BEGIN_DECLS
/* The head of the document: the tool, the contract, the backend and the
 * versions. */
void	nvkms_json_header(FILE *fp, const nvkms_ctx *ctx);
/* One GPU: its identity, allocation state, query error and disps.
 * Pass NULL for gpu when its identity could not be read.
 * nvkms_json_disp() writes the disps and nvkms_json_gpu_end() closes the GPU. */
void	nvkms_json_gpu(FILE *fp, unsigned index, const nvkms_gpu *gpu,
	    int allocated, const char *error);
void	nvkms_json_disp(FILE *fp, unsigned index, const nvkms_disp *disp);
void	nvkms_json_gpu_end(FILE *fp);
/* The end of the document. */
void	nvkms_json_end(FILE *fp);
/* One version: the string and its integer parts. */
void	nvkms_json_version(FILE *fp, const nvrm_version *v);
/* The error record of a failed run. */
void	nvkms_json_error(FILE *fp, int err, const char *msg);
/* The JSON Schema of the document. */
void	nvkms_json_schema(FILE *fp);
__END_DECLS

#endif /* _NVKMS_NVKMS_JSON_H_ */
