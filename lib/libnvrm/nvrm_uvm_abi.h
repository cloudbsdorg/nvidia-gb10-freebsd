/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_uvm_abi.h - the part of the user ABI of /dev/nvidia-uvm that the
 *   managed session uses: the native FreeBSD request words, the parameter
 *   structures (sizes and offsets as the module's nvidia_uvm_ioctl.h gives
 *   them; checked below at compile time) and the status values.  Not
 *   installed.
 */
#ifndef _NVRM_UVM_ABI_H_
#define _NVRM_UVM_ABI_H_

#include <sys/types.h>
#include <sys/ioccom.h>

#include <stddef.h>
#include <stdint.h>

#define NVRM_UVM_PATH		"/dev/nvidia-uvm"
#define NVRM_UVM_UUID_BYTES	16

/* The raw request numbers the session uses. */
enum nvrm_uvm_req {
	NVRM_UVM_REQ_INITIALIZE = 0x30000001u,
	NVRM_UVM_REQ_REGISTER_GPU_VASPACE = 25,
	NVRM_UVM_REQ_UNREGISTER_GPU_VASPACE = 26,
	NVRM_UVM_REQ_REGISTER_CHANNEL = 27,
	NVRM_UVM_REQ_UNREGISTER_CHANNEL = 28,
	NVRM_UVM_REQ_REGISTER_GPU = 37,
	NVRM_UVM_REQ_UNREGISTER_GPU = 38,
	NVRM_UVM_REQ_MM_INITIALIZE = 75
};

/*
 * The native request word: a FreeBSD ioctl(2) refuses a word with no
 * direction bit, so the raw number goes in an IOC_VOID word (the
 * initialisation family keeps its group byte).  The user's argument word
 * reaches the module as the parameter pointer.
 */
#define NVRM_UVM_NATIVE_GROUP_INIT	0x30
#define NVRM_UVM_INIT_FAMILY_MASK	0xffff0000u
#define NVRM_UVM_INIT_FAMILY		0x30000000u
#define NVRM_UVM_LOW_BYTE_MASK		0xffu
#define NVRM_UVM_LOW_WORD_MASK		0xffffu
#define NVRM_UVM_GROUP_SHIFT		8
#define NVRM_UVM_NATIVE(n)						\
	((unsigned long)(IOC_VOID |					\
	    (((n) & NVRM_UVM_INIT_FAMILY_MASK) == NVRM_UVM_INIT_FAMILY ? \
	    ((NVRM_UVM_NATIVE_GROUP_INIT << NVRM_UVM_GROUP_SHIFT) |	\
	    ((n) & NVRM_UVM_LOW_BYTE_MASK)) :				\
	    ((n) & NVRM_UVM_LOW_WORD_MASK))))

/* The initialisation flags. */
enum nvrm_uvm_init_flag {
	NVRM_UVM_INIT_DISABLE_HMM = 1ULL << 0,
	NVRM_UVM_INIT_MULTI_PROCESS = 1ULL << 1
};
#define NVRM_UVM_INIT_KNOWN	(NVRM_UVM_INIT_DISABLE_HMM | \
				    NVRM_UVM_INIT_MULTI_PROCESS)

/* The status values the session names (NV_STATUS of NVIDIA's public table). */
enum nvrm_uvm_status {
	NVRM_UVM_OK = 0,
	NVRM_UVM_ERR_INVALID_ARGUMENT = 0x1f,
	NVRM_UVM_ERR_IN_USE = 0x17,
	NVRM_UVM_ERR_UVM_ADDRESS_IN_USE = 0x68
};

#define NVRM_UVM_ALIGN8		__attribute__((aligned(8)))

typedef struct nvrm_uvm_init_params {
	uint64_t	flags NVRM_UVM_ALIGN8;
	uint32_t	rmStatus;
} nvrm_uvm_init_params;

typedef struct nvrm_uvm_mm_init_params {
	int32_t		uvmFd;
	uint32_t	rmStatus;
} nvrm_uvm_mm_init_params;

typedef struct nvrm_uvm_register_gpu_params {
	uint8_t		gpu_uuid[NVRM_UVM_UUID_BYTES];
	uint8_t		numaEnabled;
	int32_t		numaNodeId;
	int32_t		rmCtrlFd;
	uint32_t	hClient;
	uint32_t	hSmcPartRef;
	uint32_t	rmStatus;
} nvrm_uvm_register_gpu_params;

typedef struct nvrm_uvm_uuid_params {	/* UNREGISTER_GPU and _VASPACE */
	uint8_t		gpu_uuid[NVRM_UVM_UUID_BYTES];
	uint32_t	rmStatus;
} nvrm_uvm_uuid_params;

typedef struct nvrm_uvm_register_vaspace_params {
	uint8_t		gpuUuid[NVRM_UVM_UUID_BYTES];
	int32_t		rmCtrlFd;
	uint32_t	hClient;
	uint32_t	hVaSpace;
	uint32_t	rmStatus;
} nvrm_uvm_register_vaspace_params;

typedef struct nvrm_uvm_register_channel_params {
	uint8_t		gpuUuid[NVRM_UVM_UUID_BYTES];
	int32_t		rmCtrlFd;
	uint32_t	hClient;
	uint32_t	hChannel;
	uint64_t	base NVRM_UVM_ALIGN8;
	uint64_t	length NVRM_UVM_ALIGN8;
	uint32_t	rmStatus;
} nvrm_uvm_register_channel_params;

typedef struct nvrm_uvm_unregister_channel_params {
	uint8_t		gpuUuid[NVRM_UVM_UUID_BYTES];
	uint32_t	hClient;
	uint32_t	hChannel;
	uint32_t	rmStatus;
} nvrm_uvm_unregister_channel_params;

#define NVRM_UVM_SZ(t, s, a)	\
	_Static_assert(sizeof(t) == (s) && _Alignof(t) == (a), #t " layout")
#define NVRM_UVM_OF(t, f, o)	\
	_Static_assert(offsetof(t, f) == (o), #t "." #f " offset")
NVRM_UVM_SZ(nvrm_uvm_init_params, 16, 8);
NVRM_UVM_OF(nvrm_uvm_init_params, rmStatus, 8);
NVRM_UVM_SZ(nvrm_uvm_mm_init_params, 8, 4);
NVRM_UVM_OF(nvrm_uvm_mm_init_params, rmStatus, 4);
NVRM_UVM_SZ(nvrm_uvm_register_gpu_params, 40, 4);
NVRM_UVM_OF(nvrm_uvm_register_gpu_params, rmCtrlFd, 24);
NVRM_UVM_OF(nvrm_uvm_register_gpu_params, hClient, 28);
NVRM_UVM_OF(nvrm_uvm_register_gpu_params, rmStatus, 36);
NVRM_UVM_SZ(nvrm_uvm_uuid_params, 20, 4);
NVRM_UVM_OF(nvrm_uvm_uuid_params, rmStatus, 16);
NVRM_UVM_SZ(nvrm_uvm_register_vaspace_params, 32, 4);
NVRM_UVM_OF(nvrm_uvm_register_vaspace_params, hVaSpace, 24);
NVRM_UVM_OF(nvrm_uvm_register_vaspace_params, rmStatus, 28);
NVRM_UVM_SZ(nvrm_uvm_register_channel_params, 56, 8);
NVRM_UVM_OF(nvrm_uvm_register_channel_params, hChannel, 24);
NVRM_UVM_OF(nvrm_uvm_register_channel_params, base, 32);
NVRM_UVM_OF(nvrm_uvm_register_channel_params, length, 40);
NVRM_UVM_OF(nvrm_uvm_register_channel_params, rmStatus, 48);
NVRM_UVM_SZ(nvrm_uvm_unregister_channel_params, 28, 4);
NVRM_UVM_OF(nvrm_uvm_unregister_channel_params, rmStatus, 24);

#endif /* _NVRM_UVM_ABI_H_ */
