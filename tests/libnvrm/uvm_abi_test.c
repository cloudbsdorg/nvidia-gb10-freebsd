/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * uvm_abi_test.c - the UVM ABI the library carries (nvrm_uvm_abi.h) against
 * the module's own header (nvidia_uvm_ioctl.h of the UVM module's sys
 * directory, named with -I): every size, alignment and offset, the request
 * numbers, the init flags, the status values and the native request word.
 * A change to either header that the other does not follow fails here at
 * compile time.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "nvidia_uvm_ioctl.h"
#include "nvrm_uvm_abi.h"

#define SAME(a, b)	_Static_assert(sizeof(a) == sizeof(b) &&	\
	_Alignof(a) == _Alignof(b), #a " layout")
#define FIELD(a, af, b, bf)	_Static_assert(offsetof(a, af) ==	\
	offsetof(b, bf), #a "." #af)

/* Size, alignment and the place of the answer (rmStatus) of each structure;
 * the offsets of the other fields are asserted in nvrm_uvm_abi.h itself,
 * from the same specification the module's header follows. */
SAME(nvrm_uvm_init_params, UVM_INITIALIZE_PARAMS);
SAME(nvrm_uvm_mm_init_params, UVM_MM_INITIALIZE_PARAMS);
SAME(nvrm_uvm_register_gpu_params, UVM_REGISTER_GPU_PARAMS);
SAME(nvrm_uvm_uuid_params, UVM_UNREGISTER_GPU_PARAMS);
SAME(nvrm_uvm_uuid_params, UVM_UNREGISTER_GPU_VASPACE_PARAMS);
SAME(nvrm_uvm_register_vaspace_params, UVM_REGISTER_GPU_VASPACE_PARAMS);
SAME(nvrm_uvm_register_channel_params, UVM_REGISTER_CHANNEL_PARAMS);
SAME(nvrm_uvm_unregister_channel_params, UVM_UNREGISTER_CHANNEL_PARAMS);
FIELD(nvrm_uvm_init_params, rmStatus, UVM_INITIALIZE_PARAMS, rmStatus);
FIELD(nvrm_uvm_register_channel_params, rmStatus,
    UVM_REGISTER_CHANNEL_PARAMS, rmStatus);
FIELD(nvrm_uvm_register_channel_params, length,
    UVM_REGISTER_CHANNEL_PARAMS, length);

_Static_assert((unsigned)NVRM_UVM_REQ_INITIALIZE == UVM_INITIALIZE, "INITIALIZE");
_Static_assert(NVRM_UVM_REQ_REGISTER_GPU_VASPACE == UVM_REGISTER_GPU_VASPACE, "vaspace");
_Static_assert(NVRM_UVM_REQ_UNREGISTER_GPU_VASPACE == UVM_UNREGISTER_GPU_VASPACE, "unvaspace");
_Static_assert(NVRM_UVM_REQ_REGISTER_CHANNEL == UVM_REGISTER_CHANNEL, "channel");
_Static_assert(NVRM_UVM_REQ_UNREGISTER_CHANNEL == UVM_UNREGISTER_CHANNEL, "unchannel");
_Static_assert(NVRM_UVM_REQ_REGISTER_GPU == UVM_REGISTER_GPU, "gpu");
_Static_assert(NVRM_UVM_REQ_UNREGISTER_GPU == UVM_UNREGISTER_GPU, "ungpu");
_Static_assert(NVRM_UVM_REQ_MM_INITIALIZE == UVM_MM_INITIALIZE, "mm");
_Static_assert(NVRM_UVM_INIT_DISABLE_HMM == UVM_INIT_FLAGS_DISABLE_HMM, "hmm");
_Static_assert(NVRM_UVM_INIT_MULTI_PROCESS == UVM_INIT_FLAGS_MULTI_PROCESS_SHARING_MODE, "mp");
_Static_assert(NVRM_UVM_INIT_KNOWN == UVM_INIT_FLAGS_MASK, "flags mask");
_Static_assert((unsigned)NVRM_UVM_ERR_INVALID_ARGUMENT == (unsigned)NV_ERR_INVALID_ARGUMENT, "status");
_Static_assert((unsigned)NVRM_UVM_ERR_IN_USE == (unsigned)NV_ERR_IN_USE, "status");
_Static_assert((unsigned)NVRM_UVM_ERR_UVM_ADDRESS_IN_USE == (unsigned)NV_ERR_UVM_ADDRESS_IN_USE, "status");
_Static_assert(NVRM_UVM_UUID_BYTES == sizeof(NvProcessorUuid), "uuid");

/* Where every field the library fills sits, in the library's structure and
 * in the module's. */
struct offs {
	const char	*name;
	size_t		lib, mod;
};
#define OFFS1(lt, mt, f) { #lt "." #f, offsetof(lt, f), offsetof(mt, f) }
#define OFFS(...)	OFFS1(__VA_ARGS__)
#define GPU		nvrm_uvm_register_gpu_params, UVM_REGISTER_GPU_PARAMS
#define VAS		nvrm_uvm_register_vaspace_params, \
			    UVM_REGISTER_GPU_VASPACE_PARAMS
#define CHAN		nvrm_uvm_register_channel_params, \
			    UVM_REGISTER_CHANNEL_PARAMS
static const struct offs fields[] = {
	OFFS(nvrm_uvm_init_params, UVM_INITIALIZE_PARAMS, flags),
	OFFS(nvrm_uvm_mm_init_params, UVM_MM_INITIALIZE_PARAMS, uvmFd),
	OFFS(GPU, gpu_uuid), OFFS(GPU, rmCtrlFd), OFFS(GPU, hClient),
	OFFS(GPU, hSmcPartRef),
	OFFS(VAS, gpuUuid), OFFS(VAS, rmCtrlFd), OFFS(VAS, hClient),
	OFFS(VAS, hVaSpace),
	OFFS(CHAN, gpuUuid), OFFS(CHAN, hChannel), OFFS(CHAN, base),
	OFFS(nvrm_uvm_uuid_params, UVM_UNREGISTER_GPU_PARAMS, gpu_uuid),
	OFFS(nvrm_uvm_unregister_channel_params,
	    UVM_UNREGISTER_CHANNEL_PARAMS, hChannel),
	OFFS(nvrm_uvm_unregister_channel_params,
	    UVM_UNREGISTER_CHANNEL_PARAMS, hClient),
};

int
main(void)
{
	static const unsigned req[] = { UVM_INITIALIZE, UVM_REGISTER_GPU,
	    UVM_REGISTER_CHANNEL, UVM_MM_INITIALIZE, UVM_UNREGISTER_GPU };
	unsigned i, bad = 0;

	/* the native request word is the module's own */
	for (i = 0; i < sizeof(req) / sizeof(req[0]); i++)
		if (NVRM_UVM_NATIVE(req[i]) != UVM_IOCTL_NATIVE(req[i]) ||
		    uvm_ioctl_native_decode(NVRM_UVM_NATIVE(req[i])) != req[i]) {
			printf("FAIL native word of %#x\n", req[i]);
			bad++;
		}
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
		if (fields[i].lib != fields[i].mod) {
			printf("FAIL offset of %s: %zu, the module's is %zu\n",
			    fields[i].name, fields[i].lib, fields[i].mod);
			bad++;
		}
	printf("uvm_abi_test: %u checks, %u failed\n",
	    (unsigned)(sizeof(req) / sizeof(req[0]) +
	    sizeof(fields) / sizeof(fields[0])), bad);
	return (bad != 0);
}
