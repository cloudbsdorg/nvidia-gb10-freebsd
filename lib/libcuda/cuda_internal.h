/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_INTERNAL_H_
#define CUDA_NATIVE_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include <cuda.h>

/* The number of devices the library exposes at once.  The limit counts the
 * visible devices, the selected ones.  A provider may report more devices
 * than the limit; the ones that no filter selects are not exposed.  Without
 * a filter the visible set is every provider device, so a provider that
 * reports more devices than the limit is an invalid value. */
#define CUDA_NATIVE_MAX_DEVICES 64
/* The number of provider devices the registry can hold.  This is a buffer
 * bound, not the policy limit: a provider may report more devices than the
 * library exposes, and a visibility list may then name more distinct devices
 * than the library exposes. */
#define CUDA_NATIVE_MAX_PHYSICAL_DEVICES 128
#define CUDA_NATIVE_VERSION_TEXT_MAX 255
#define CUDA_NATIVE_CONTEXT_MAGIC 0x43545831U

typedef struct cuda_native_version {
	int available;
	char string[512];
	uint32_t major;
	uint32_t minor;
	uint32_t patch;
	char suffix[256];
	const char *reason;
} cuda_native_version;

typedef struct cuda_device_ops cuda_device_ops;
typedef cuda_device_ops cuda_provider;
typedef struct cuda_device cuda_device;
typedef struct cuda_context cuda_context;
typedef struct cuda_mem_ops cuda_mem_ops;
typedef struct cuda_sync_ops cuda_sync_ops;
typedef struct cuda_vmm_ops cuda_vmm_ops;
struct cuda_vmm_mapping;

/* The kind of a provider.  The kind is the one fact about a provider: it
 * decides whether the provider takes the fake profiles named by
 * CUDA_NATIVE_FAKE_PROFILE, and only the synthetic kind applies them. */
enum cuda_provider_kind {
	/* A provider of synthetic devices, driven by the fake profiles. */
	CUDA_PROVIDER_SYNTHETIC,
	/* A provider of real devices: it discovers them through the
	 * resource manager and opens no device of its own. */
	CUDA_PROVIDER_NATIVE
};

struct CUctx_st {
	unsigned magic;
	unsigned references;
	cuda_device *device;
	/* What the provider holds for this context: an RM client and a
	 * device for the nvrm provider, a synthetic model for the fake
	 * one.  It is null when the provider has no memory backend. */
	void *provider_context;
	/* Allocations taken out of the registry whose provider free is not
	 * done: the teardown of the context waits for them. */
	unsigned pending;
};

struct cuda_device {
	const cuda_provider *provider;
	unsigned physical_index;
	struct CUctx_st primary_state;
	/* The last release of the primary context is tearing it down: a
	 * retain waits for it, so it never meets what is being freed. */
	int closing;
};

/*
 * What a provider's memory backend offers.  The shared code owns the CUDA
 * contract; the provider owns the memory: the nvrm provider asks the
 * resource manager for video and system memory, the fake provider makes
 * its own.  A provider without this table answers no memory call: the
 * library then reports CUDA_ERROR_NOT_SUPPORTED with a reason.
 */
struct cuda_mem_ops {
	/* One context: the provider opens what the context needs (the nvrm
	 * provider opens an RM client for the device of the context). */
	CUresult (*context_create)(unsigned index, void **context);
	CUresult (*context_destroy)(void *context);
	/* A device allocation: memory the GPU addresses.  The device
	 * pointer is the address the GPU knows the memory by. */
	CUresult (*device_alloc)(void *context, size_t bytes, void **object,
	    uint64_t *device_ptr);
	CUresult (*device_free)(void *object);
	/* A host allocation: system memory the caller writes to.  The host
	 * address is the address the caller writes at. */
	CUresult (*host_alloc)(void *context, size_t bytes, void **object,
	    void **host_address, uint64_t *device_ptr);
	CUresult (*host_free)(void *object);
	/* Read and write the memory of an object, by the CPU. */
	CUresult (*read)(void *object, uint64_t offset, void *buffer,
	    size_t bytes);
	CUresult (*write)(void *object, uint64_t offset, const void *buffer,
	    size_t bytes);
	/* The memory of the device the context belongs to. */
	CUresult (*info)(void *context, size_t *free_bytes, size_t *total_bytes);
};

/* A context the caller created with cuCtxCreate.  The public handle is the
 * CUctx_st inside it. */
struct cuda_context {
	struct CUctx_st state;
	struct cuda_context *next;
};

/* One allocation of a context: the device pointer the caller holds, the
 * provider's object behind it and the CPU view of a host allocation. */
typedef struct cuda_allocation {
	CUdeviceptr device_ptr;
	void *object;
	void *host_address;
	size_t bytes;
	int host;
	/* A module global: the module owns it, the caller cannot free it. */
	int module_owned;
	/* A range of an address reservation that holds physical memory
	 * (cuMemMap): the mapping owns it, cuMemUnmap ends it, and the bytes
	 * of the object start object_offset bytes into it (cuda_vmm_internal.h). */
	struct cuda_vmm_mapping *vmm;
	uint64_t object_offset;
	/* Host memory of the caller that cuMemHostRegister made known: it has
	 * no provider object and no device address, and cuMemHostUnregister
	 * ends it. */
	int registered;
	/* Calls using the allocation now (a copy, a fill): the free waits for
	 * them, so the memory a call reads is never freed under it. */
	unsigned busy;
	struct CUctx_st *context;
	struct cuda_allocation *next;
} cuda_allocation;

/* ---- the PTX scan: what a launch needs to know about a module ----------- */

#define CUDA_PTX_NAME_MAX 256
/* The most a kernel's parameters may weigh: the limit of CUDA 12.1 and later. */
#define CUDA_PTX_PARAM_BYTES_MAX 32764
#define CUDA_PTX_MAX_ENTRIES 4096
#define CUDA_PTX_MAX_PARAMS 4096
#define CUDA_PTX_MAX_GLOBALS 4096

typedef struct cuda_ptx_param {
	unsigned offset;	/* in the parameter buffer */
	unsigned size;
	unsigned align;
} cuda_ptx_param;

typedef struct cuda_ptx_entry {
	char name[CUDA_PTX_NAME_MAX];
	cuda_ptx_param *params;
	unsigned nparams;
	unsigned param_bytes;	/* the size of the parameter buffer */
	unsigned static_shared;	/* bytes of .shared the kernel declares */
	unsigned max_threads;	/* .maxntid product, 0 when none */
	unsigned req_block[3];	/* .reqntid: the exact block, if have_req */
	int have_req;
} cuda_ptx_entry;

typedef struct cuda_ptx_global {
	char name[CUDA_PTX_NAME_MAX];
	size_t size;
} cuda_ptx_global;

typedef struct cuda_ptx_info {
	cuda_ptx_entry *entries;
	unsigned nentries;
	cuda_ptx_global *globals;
	unsigned nglobals;
	unsigned ptx_version;	/* of the .version, major * 10 + minor */
	unsigned line;		/* of the first error */
	char error[160];
} cuda_ptx_info;

/* Scan a PTX module: 0 and the entries, the parameter layout of each and
 * the module globals; -1 and info->error / info->line on the first error. */
int cuda_ptx_scan(const char *text, size_t len, cuda_ptx_info *info);
void cuda_ptx_free(cuda_ptx_info *info);

/* ---- the compiler seam: PTX text to the code of the GPU ------------------- */

typedef struct cuda_code_entry {
	char name[CUDA_PTX_NAME_MAX];
	unsigned char *code;
	size_t code_bytes;
	unsigned gprs;
	unsigned shared_bytes;
	unsigned local_bytes;
} cuda_code_entry;

typedef struct cuda_code {
	cuda_code_entry *entries;
	unsigned nentries;
} cuda_code;

/* The compiler is a helper program (see cuda_compiler.c for its contract).
 * 0 on success; on failure a CUDA result and the diagnostic text in diag. */
CUresult cuda_compiler_compile(const char *ptx, size_t len, unsigned sm,
    cuda_code *code, char *diag, size_t diag_size);
void cuda_code_free(cuda_code *code);
/* The code of the kernel of this name, or null. */
const cuda_code_entry *cuda_code_find(const cuda_code *code, const char *name);
/* Parse the helper's answer (exposed so a test can drive the parser). */
int cuda_code_parse(const unsigned char *data, size_t len, cuda_code *code,
    char *diag, size_t diag_size);

/* ---- the launch backend seam ---------------------------------------------- */

typedef struct cuda_launch_request {
	const cuda_ptx_entry *entry;
	const cuda_code_entry *code;	/* null when the backend needs none */
	unsigned grid[3];
	unsigned block[3];
	unsigned shared_bytes;		/* dynamic shared memory */
	const void *params;		/* packed per the entry's layout */
	size_t param_bytes;
} cuda_launch_request;

typedef struct cuda_module_image {
	const char *ptx;
	size_t ptx_len;
	const cuda_ptx_info *info;
	const cuda_code *code;		/* null when the backend needs none */
} cuda_module_image;

/*
 * What a provider offers to run kernels.  The shared code owns the CUDA
 * contract (handles, names, parameter layout, limits); the provider only
 * loads a module and runs a launch it has been given.  The fake provider
 * records the launch; the nvrm provider hands it to libnvrm.
 */
typedef struct cuda_launch_ops {
	/* Optional: whether the provider can run kernels at all on this
	 * system.  It is asked before the PTX compiler runs, so the first
	 * refusal a caller reads is the real blocker. */
	CUresult (*ready)(void);
	/* The provider runs compiled code: the library runs the PTX
	 * compiler before module_load and hands the code over. */
	int needs_code;
	CUresult (*module_load)(void *context, const cuda_module_image *image,
	    void **module);
	CUresult (*module_unload)(void *module);
	/* Run one launch and return when it is done. */
	CUresult (*launch)(void *context, void *module,
	    const cuda_launch_request *request);
} cuda_launch_ops;

/* The module registry: modules go with their context. */
void cuda_module_drop_context(struct CUctx_st *context);
/* The stream and event registry: they go with their context too. */
void cuda_sync_drop_context(struct CUctx_st *context);

/* The fake launch backend: tests install an executor that plays the part
 * of the GPU and reads the launch it gets. */
typedef CUresult (*cuda_fake_executor)(const cuda_launch_request *request,
    void *user);
void cuda_fake_set_executor(cuda_fake_executor executor, void *user);
unsigned cuda_fake_launch_count(void);
/* Fresh fake device memory holds 0xa5 instead of zeros. */
void cuda_fake_set_poison(int on);
#ifdef CUDA_NATIVE_TESTING
/* A hook the fake memory calls when it starts a read, a write or a free
 * (before it touches the memory): tests block a call in flight with it. */
enum { CUDA_FAKE_OP_READ, CUDA_FAKE_OP_WRITE, CUDA_FAKE_OP_FREE };
typedef void (*cuda_fake_hook)(int op, void *user);
void cuda_fake_set_hook(cuda_fake_hook hook, void *user);
#endif

struct cuda_device_ops {
	const char *backend;
	/* The kind of the provider: it is the one fact about a provider.
	 * The registry applies the profile selection under this kind, and
	 * the library reports the capability from it, so the capability and
	 * the handling cannot disagree. */
	enum cuda_provider_kind kind;
	/* The provider applies the profile selection the registry hands it:
	 * the comma-separated list of profile names, or null when the
	 * environment names none.  A provider that takes no profile has no
	 * selection call. */
	CUresult (*select)(const char *list);
	CUresult (*enumerate)(unsigned *count);
	CUresult (*name)(unsigned index, char *name, int len);
	CUresult (*uuid)(unsigned index, CUuuid *uuid);
	CUresult (*memory)(unsigned index, size_t *bytes);
	CUresult (*attribute)(unsigned index, CUdevice_attribute attribute,
	    int *value);
	/* The memory backend of the provider, or null when it has none. */
	const cuda_mem_ops *mem;
	/* The launch backend of the provider, or null when it has none. */
	const cuda_launch_ops *launch;
	/* The stream and event backend of the provider, or null when it has
	 * none (cuda_sync_internal.h). */
	const cuda_sync_ops *sync;
	/* The virtual memory backend of the provider, or null when it has
	 * none (cuda_vmm_internal.h). */
	const cuda_vmm_ops *vmm;
};

extern const cuda_provider cuda_fake_provider;
extern const cuda_provider cuda_nvrm_provider;
#ifdef CUDA_NATIVE_TESTING
CUresult cuda_nvrm_test_context(void **context);
CUresult cuda_nvrm_test_destroy(void *context);
const cuda_launch_ops *cuda_nvrm_test_launch_ops(void);
const cuda_sync_ops *cuda_nvrm_test_sync_ops(void);
const cuda_vmm_ops *cuda_nvrm_test_vmm_ops(void);
void cuda_module_test_no_launch(int on);
/* A test gives the modules of every context these launch ops, in place of
 * the ones of the provider; a null pointer takes them away. */
void cuda_module_test_ops(const cuda_launch_ops *ops);
#endif

CUresult cuda_registry_initialize(void);
CUresult cuda_registry_result(void);
unsigned cuda_registry_count(void);
cuda_device *cuda_registry_get(CUdevice device);
CUdevice cuda_registry_ordinal(const cuda_device *device);
/* The context of the calling thread, or null when it has none. */
struct CUctx_st *cuda_current_context(void);
CUresult cuda_registry_current_set(void *context);
CUresult cuda_registry_primary_retain(CUcontext *context,
    cuda_device *device);
CUresult cuda_registry_primary_release(cuda_device *device);
/* A context the caller created with cuCtxCreate. */
CUresult cuda_registry_context_create(cuda_device *device,
    void *provider_context, CUcontext *context);
CUresult cuda_registry_context_destroy(CUcontext context);
/* The provider context of a context, or null when it has none. */
void *cuda_registry_context_provider(CUcontext context);
/* The device a context belongs to, or null. */
cuda_device *cuda_registry_context_device(CUcontext context);
/* The allocations of the contexts.  The registry owns them: it knows which
 * context an allocation belongs to, and it frees them when the context
 * goes away. */
CUresult cuda_registry_allocate(struct CUctx_st *context, int host,
    size_t bytes, cuda_allocation **allocation);
/* Use the allocation of the calling thread's context that holds a device
 * address: the allocation stays alive until cuda_registry_release().  The
 * result says why there is none. */
cuda_allocation *cuda_registry_acquire_at(CUdeviceptr pointer,
    struct CUctx_st *context, CUresult *result);
void cuda_registry_release(cuda_allocation *entry);
/* Use the registered host allocation that holds [address, address+bytes),
 * for the host side of a copy: the allocation stays alive until
 * cuda_registry_release(), so a free of it waits.  Null when no allocation
 * holds the range: the memory is the caller's own, and the call goes on
 * without a reference.  A host buffer used after its free is the caller's use
 * after free, as with free(3). */
cuda_allocation *cuda_registry_acquire_host(const void *address, size_t bytes);
/* Put registered host memory in the registry unless it overlaps host memory
 * it holds: CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED, then. */
CUresult cuda_registry_insert_registered(cuda_allocation *entry);
/* Take an allocation out of the registry, after the checks of a free (it is
 * not a module global, it belongs to the context) made under the same lock
 * as the removal, so a second free gets a clean refusal.  It waits for the
 * calls that use the allocation.  The caller owns it afterwards and frees it
 * with the provider; the result says why there is none. */
cuda_allocation *cuda_registry_take_for(CUdeviceptr device_ptr,
    struct CUctx_st *context, CUresult *result);
/* The same for a host allocation, found by its host address. */
cuda_allocation *cuda_registry_take_host_for(void *address,
    struct CUctx_st *context, CUresult *result);
/* The same for a mapping of the virtual memory calls, found by the address
 * it starts at (cuda_vmm_internal.h). */
cuda_allocation *cuda_registry_take_mapping(CUdeviceptr device_ptr,
    struct CUctx_st *context, CUresult *result);
/* The same for registered host memory, found by the address it was
 * registered at (cuMemHostUnregister). */
cuda_allocation *cuda_registry_take_registered(void *address,
    struct CUctx_st *context, CUresult *result);
/* Put an allocation the caller made in the registry, and be done with a
 * taken allocation whose memory the caller has dealt with. */
void cuda_registry_insert(cuda_allocation *entry);
void cuda_registry_finish(cuda_allocation *entry);
/* Take an allocation out of the registry whatever it is (the globals of a
 * module).  The caller owns it afterwards and frees it with the provider. */
cuda_allocation *cuda_registry_take(CUdeviceptr device_ptr);
/* Free a taken allocation with the provider it came from, and let the
 * teardown of its context go on. */
void cuda_registry_free_allocation(cuda_allocation *entry);

/* The reason of the last failure of the calling thread.  A failure that
 * names no reason leaves the reason of the thread as it was. */
void cuda_reason_set(const char *text);
void cuda_reason_clear(void);

int cuda_version_parse(cuda_native_version *version, const char *raw);
int cuda_version_make(cuda_native_version *version, uint32_t major,
    uint32_t minor, uint32_t patch, unsigned parts);
int cuda_version_format(const cuda_native_version *version, char *output,
    size_t output_size);
void cuda_uuid_text(const CUuuid *uuid, char text[41]);

#endif
