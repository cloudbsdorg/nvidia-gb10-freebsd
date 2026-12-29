/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_device.h - libnvrm: the context and the discovery of devices:
 *   enumerate, close, the versions and the device accessors.
 */
#ifndef _NVRM_DEVICE_H_
#define _NVRM_DEVICE_H_

#include <sys/cdefs.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_info.h>
#include <nvrm/nvrm_version.h>

typedef struct nvrm_ctx nvrm_ctx;
typedef struct nvrm_device nvrm_device;

/* NVKMS's exclusive bound for ordinary RM device instances (NV_MAX_DEVICES). */
#define NVRM_RM_DEVICE_INSTANCE_COUNT	32U

#define NVRM_ENUM_ALLOW_ALLOC		0x2	/* bit 0 was a retired flag: refused */
#define NVRM_ENUM_KNOWN_FLAGS		NVRM_ENUM_ALLOW_ALLOC

typedef struct nvrm_enum_opts {
	const char	*backend;	/* NULL: NVRM_BACKEND, else best probe */
	/*
	 * Zero-initialize the structure: nvrm_enum_opts o = { 0 };.  With no
	 * flag set, or with opts NULL, the descriptors keep only the RM control
	 * and free escapes and no mapping right (least privilege), which is all
	 * that reading device information needs.  A caller that will allocate
	 * RM objects after cap_enter() must set NVRM_ENUM_ALLOW_ALLOC before
	 * the limit is applied: Capsicum rights can only be narrowed, so they
	 * cannot be asked for later.  The descriptor never has a mapping right,
	 * with or without this flag: this version of libnvrm
	 * has no call that maps device memory, inside or outside capability mode.
	 * A bit this library does not know is refused with NVRM_E_INVAL, so a
	 * caller built for an older meaning of the member cannot silently get
	 * other rights.
	 */
	unsigned	flags;
	/* Room for later options.  Must be zero: a nonzero value is refused
	 * with NVRM_E_INVAL, so a caller built for a later meaning of these
	 * members cannot silently get this version's behaviour.  Part of the
	 * NVRM_1.0 layout, which is provisional until the first package
	 * release (see above): nothing built against another layout was ever
	 * released. */
	uint32_t	reserved[4];
} nvrm_enum_opts;

__BEGIN_DECLS
/*
 * Open the control device, check the RM version, list the probed GPUs, attach
 * them, query each one, and limit the descriptors for Capsicum.  On failure
 * *ctxp is NULL and err (if not NULL) holds a one-line message.  No GPU is not
 * a failure: it returns NVRM_OK with nvrm_device_count() 0.
 */
int		nvrm_enumerate(nvrm_ctx **ctxp, const nvrm_enum_opts *opts,
		    char *err, size_t errlen);
void		nvrm_close(nvrm_ctx *ctx);

const char	*nvrm_backend_name(const nvrm_ctx *ctx);
const nvrm_str	*nvrm_rm_running_version(const nvrm_ctx *ctx);
const nvrm_version *nvrm_driver_version(const nvrm_ctx *ctx);
const nvrm_version *nvrm_rm_api_version(const nvrm_ctx *ctx);
const nvrm_version *nvrm_built_for_version(void);
const nvrm_version *nvrm_library_version(void);
const nvrm_version *nvrm_symbol_version(void);
const nvrm_version *nvrm_schema_version(void);
unsigned	nvrm_device_count(const nvrm_ctx *ctx);
nvrm_device	*nvrm_device_get(const nvrm_ctx *ctx, unsigned index);
const nvrm_device_info *nvrm_device_info_get(const nvrm_device *dev);
/* Write the RM device instance recorded at attach. Return false without
 * writing when instance is NULL or the provider has no mapping. */
bool		nvrm_device_rm_instance(const nvrm_device *dev, uint32_t *instance);
/* Query again through the already open descriptors (works in capability mode). */
int		nvrm_device_refresh(nvrm_device *dev);
/* Video heap or system-wide managed RAM and its free estimate in bytes.
 * Unified GPUs share these pages. This is not a per-device allocation limit. Outputs change
 * only on success. Returns NVRM_E_NOTSUP when the source is unavailable. */
int		nvrm_device_memory_info(const nvrm_device *dev, uint64_t *free_bytes,
		    uint64_t *total_bytes);
__END_DECLS

#endif /* _NVRM_DEVICE_H_ */
