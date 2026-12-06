/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test.c - the RM backend's memory and VA calls (nvrm_rm_mem.c, Track
 * #2419) against a scripted kernel.  The discovery escapes are the ones of
 * scripted_rm.h (rm_test.c); this file stands a memory model in front of
 * them: several RM sessions (one per descriptor, as the RM has them), the
 * VA space, virtual and physical memory objects, GPU and CPU mappings and
 * export and import by descriptor, built from NVIDIA's own structures and
 * checking every request.  Each error path of the backend is driven by
 * making one step of the scripted kernel fail.  No driver and no hardware.
 *
 * The device node of the GPU comes from the card list (minor 1 here, as on
 * amp001, where a BMC display chip is the minor 0): nothing here or in the
 * library names /dev/nvidia0.
 */
#include <sys/param.h>
#include <sys/capsicum.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <malloc_np.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvmisc.h>
#include <nvos.h>
#include <nvgputypes.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <nv-unix-nvos-params-wrappers.h>
#include <alloc/alloc_channel.h>
#include <class/cl0000.h>
#include <class/cl003e.h>
#include <class/cl0040.h>
#include <class/cl0070.h>
#include <class/cl0071.h>
#include <class/cl0080.h>
#include <class/cl2080.h>
#include <class/cl2080_notification.h>
#include <class/cl50a0.h>
#include <class/cl90f1.h>
#include <ctrl/ctrl0000/ctrl0000client.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0000/ctrl0000unix.h>
#include <ctrl/ctrl0041.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrl2080/ctrl2080bios.h>
#include <ctrl/ctrl2080/ctrl2080bus.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>
#include <ctrl/ctrlc36f.h>
#include <ctrl/ctrla06c.h>

#include "nvrm_rm_priv.h"	/* struct nvrm_gpu: the card-list test below */
#include "nvrm_rm_sys.h"
#include "t.h"

#include "fault_calloc.h"

#include "scripted_rm.h"
#include "scripted_mem.h"

/* The allocator fills what is freed with a pattern: a record that is read
 * after it was freed holds a pointer that goes nowhere, and the read fails
 * at once instead of finding the old value by luck. */
const char *malloc_conf = "junk:true";

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}


/* ---- helpers ------------------------------------------------------------------ */

static nvrm_ctx *ctx;

static void
up(void)
{
	nvrm_enum_opts o = { "rm" };
	char err[300];

	reset_all();
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	if (ctx == NULL) {
		printf("fatal: enumerate failed: %s (kernel: %s)\n", err,
		    K.badmsg);
		exit(1);
	}
}

static void
down(const char *what)
{
	nvrm_close(ctx);
	ctx = NULL;
	if (K.bad || live_memory() != 0)
		printf("FAIL after %s: kernel refused %d requests (last: %s), "
		    "%d memory objects live\n", what, K.bad, K.badmsg,
		    live_memory());
	CHECK_EQ(K.bad, 0);
	CHECK_EQ(live_memory(), 0);
}

static int
open_cl(unsigned flags, nvrm_client **cl, char *err, size_t errlen)
{
	nvrm_open_opts o = { 0, flags, 2, 2 };

	*cl = NULL;
	return (nvrm_client_open(nvrm_device_get(ctx, 0), &o, cl, err, errlen));
}

static nvrm_client *
client(unsigned flags)
{
	char err[300];
	nvrm_client *cl;

	CHECK_EQ(open_cl(flags, &cl, err, sizeof(err)), NVRM_OK);
	if (cl == NULL) {
		printf("fatal: device open failed: %s (kernel: %s)\n", err,
		    K.badmsg);
		exit(1);
	}
	return (cl);
}

static int
alloc(nvrm_client *cl, int kind, uint64_t bytes, uint64_t ps, nvrm_mem **m)
{
	nvrm_mem_params p = { 0, (uint32_t)kind, 0, 0, bytes, 0, ps };

	*m = NULL;
	return (nvrm_mem_alloc(cl, &p, m));
}

static uint64_t
reserve(nvrm_client *cl, uint64_t bytes, uint32_t flags)
{
	nvrm_va_params p = { 0, flags, bytes, 0, 0 };
	uint64_t va = 0;

	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	return (va);
}

static int
map_gpu(nvrm_mem *m, uint64_t va, uint32_t flags)
{
	nvrm_gpu_map_params p = { 0, flags, va, 0, 0 };

	return (nvrm_mem_map_gpu(m, &p));
}

static uint64_t
page_of(nvrm_mem *m)
{
	nvrm_mem_info mi = { sizeof(mi) };

	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	return (mi.page_size);
}

static nvrm_mem_info
info_of(nvrm_mem *m)
{
	nvrm_mem_info mi = { sizeof(mi) };

	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	return (mi);
}

static uint64_t
failed(nvrm_client *cl)
{
	nvrm_client_stats st = { 0 };

	nvrm_client_stats_get(cl, &st);
	return (st.failed_releases);
}

#define HAS(cl, s)	CHECK(strstr(nvrm_client_errmsg(cl), (s)) != NULL)

static void
has_surface_error(nvrm_client *cl)
{
	char want[128];

	snprintf(want, sizeof(want), "NV0041_CTRL_CMD_GET_SURFACE_INFO failed "
	    "(RM status 0x%x)", (unsigned)NV_ERR_INVALID_OBJECT);
	CHECK_STR(nvrm_client_errmsg(cl), want);
}

/* ---- the client ------------------------------------------------------------- */

static void
test_open(void)
{
	nvrm_vaspace_info vi = { 0 };
	nvrm_client *cl;
	unsigned i;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	/* a session of its own: its own version check, client, device and
	 * VA space; the VA range is [vaBase, vaSize): vaSize is the limit
	 * plus one (nvos.h) */
	CHECK_EQ(M.nversion, 1);
	CHECK_EQ(M.ndevice, 1);
	CHECK_EQ(M.nvaspace, 1);
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	CHECK_EQ(vi.base, 0x100000);
	CHECK_EQ(vi.end, 1ULL << 40);
	/* the spare mapping descriptors are the GPU's node from the card list */
	CHECK_EQ(M.map_opens, 2);
	CHECK_STR(M.last_map_path, "/dev/nvidia1");
	/* the session keeps the CPU mapping escapes only with the opt-in, and
	 * every other escape in both kinds of client */
	CHECK(session_allows(M.session_fd, IOC_MAP_MEMORY_T));
	CHECK(session_allows(M.session_fd, IOC_UNMAP_MEMORY_T));
	for (i = 0; i < nitems(base_escapes); i++)
		CHECK(session_allows(M.session_fd, base_escapes[i]));
	nvrm_client_close(cl);
	cl = client(0);
	CHECK(!session_allows(M.session_fd, IOC_MAP_MEMORY_T));
	CHECK(!session_allows(M.session_fd, IOC_UNMAP_MEMORY_T));
	for (i = 0; i < nitems(base_escapes); i++)
		CHECK(session_allows(M.session_fd, base_escapes[i]));
	nvrm_client_close(cl);
	/* a small window above a nonzero base: the end is vaSize itself */
	M.va_base = 0x100000;
	M.va_size = 0x200000;
	cl = client(0);
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	CHECK_EQ(vi.base, 0x100000);
	CHECK_EQ(vi.end, 0x200000);
	CHECK_EQ(vi.free_bytes, 0x100000);
	nvrm_client_close(cl);
	down("open");
}

static void
test_open_failures(void)
{
	nvrm_client *cl;
	char err[300];
	int n;

	up();
	/* the RM's VA space is empty, or inverted */
	M.va_size = 0;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	CHECK(cl == NULL && strstr(err, "empty VA space") != NULL);
	M.va_base = 0x200000;
	M.va_size = 0x200000;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	M.va_base = 0x100000;
	M.va_size = 1ULL << 40;
	/* each allocation of the open refused by the RM */
	M.fail_cls = NV01_DEVICE_0;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "NV01_DEVICE_0 allocation failed (RM status") != NULL);
	M.fail_cls = FERMI_VASPACE_A;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "FERMI_VASPACE_A") != NULL);
	/* the GPU's id info, and attaching it to the session */
	K.fail_ctl_cmd = NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2;
	K.fail_ctl_status = NV_ERR_INVALID_ARGUMENT;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "GET_ID_INFO_V2") != NULL);
	K.fail_ctl_cmd = NV0000_CTRL_CMD_GPU_ATTACH_IDS;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "GPU_ATTACH_IDS") != NULL);
	K.fail_ctl_cmd = -1;
	M.fail_nr = NV_ESC_ATTACH_GPUS_TO_FD;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "NV_ESC_ATTACH_GPUS_TO_FD failed") != NULL);
	/* a failed ioctl(2) is an I/O error, not an RM status */
	M.fail_nr = NV_ESC_RM_CONTROL;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "the system call failed") != NULL);
	/* the session's control device cannot be opened */
	K.fail_open = 1;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_OPEN);
	K.fail_open = 0;
	/* the spare device nodes cannot be opened */
	M.fail_map_open = 1;
	CHECK_EQ(open_cl(NVRM_OPEN_ALLOW_MAP, &cl, err, sizeof(err)), NVRM_E_OPEN);
	CHECK(strstr(err, "cannot open /dev/nvidia1") != NULL);
	M.fail_map_open = 0;
	/* the session descriptor, or a spare, cannot be limited */
	M.prelimit_session = 1;
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_E_CAPSICUM);
	CHECK(strstr(err, "cannot limit the descriptors") != NULL);
	M.prelimit_map = 1;
	CHECK_EQ(open_cl(NVRM_OPEN_ALLOW_MAP, &cl, err, sizeof(err)), NVRM_E_CAPSICUM);
	CHECK(strstr(err, "cannot limit /dev/nvidia1") != NULL);
	/* a GPU the OS layer gave no device node: GPU mappings only */
	nvrm_device_get(ctx, 0)->gpu->have_card = 0;
	CHECK_EQ(open_cl(NVRM_OPEN_ALLOW_MAP, &cl, err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "open without NVRM_OPEN_ALLOW_MAP") != NULL);
	CHECK_EQ(open_cl(0, &cl, err, sizeof(err)), NVRM_OK);
	nvrm_client_close(cl);
	nvrm_device_get(ctx, 0)->gpu->have_card = 1;
	/* every allocation of the open in turn */
	for (n = 1; n < 30; n++) {
		fail_calloc_at(n);
		if (open_cl(NVRM_OPEN_ALLOW_MAP, &cl, err, sizeof(err)) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_client_close(cl);
			break;
		}
		fail_calloc_at(0);
		CHECK(cl == NULL);
	}
	CHECK(n > 1 && n < 30);
	down("open failures");
}

/* ---- VA and memory --------------------------------------------------------------- */

/* Bytes this thread holds on the heap now (allocated minus freed). */
static int64_t
heap_held(void)
{
	uint64_t a = 0, d = 0;
	size_t sz = sizeof(a);

	mallctl("thread.allocated", &a, &sz, NULL, 0);
	sz = sizeof(d);
	mallctl("thread.deallocated", &d, &sz, NULL, 0);
	return ((int64_t)(a - d));
}

/* Open, reserve, close; with refuse set the RM refuses the release that the
 * close makes.  Returns what the round left on the heap. */
static int64_t
close_round(int refuse)
{
	int64_t before;
	nvrm_client *cl;

	before = heap_held();
	cl = client(0);
	(void)reserve(cl, 1 * MiB, 0);
	if (refuse) {
		M.status_nr = NV_ESC_RM_FREE;
		M.status_val = NV_ERR_STATE_IN_USE;
	}
	nvrm_client_close(cl);
	M.status_nr = -1;
	return (heap_held() - before);
}

static void
test_reserve(void)
{
	nvrm_va_params p = { 0, 0, 2 * MiB, 0, 0 };
	nvrm_client *cl;
	uint64_t va;
	int kept;

	up();
	cl = client(0);
	va = reserve(cl, 1 * MiB, NVRM_VA_SPARSE);
	CHECK_EQ(M.nvirtual, 1);
	CHECK_EQ(M.last_alloc.offset, va);
	CHECK_EQ(M.last_alloc.size, 1 * MiB);
	CHECK((M.last_alloc.flags & NVOS32_ALLOC_FLAGS_SPARSE) != 0);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	va = reserve(cl, 1 * MiB, 0);
	CHECK((M.last_alloc.flags & NVOS32_ALLOC_FLAGS_SPARSE) == 0);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	/* refused, or the call fails: nothing is left behind */
	M.fail_cls = NV50_MEMORY_VIRTUAL;
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RM);
	HAS(cl, "NV50_MEMORY_VIRTUAL allocation failed");
	M.fail_nr = NV_ESC_RM_ALLOC;
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_IO);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_NOMEM);
	fail_calloc_at(2);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* a release the RM refuses keeps the reservation; a retry frees it */
	va = reserve(cl, 1 * MiB, 0);
	M.status_nr = NV_ESC_RM_FREE;
	M.status_val = NV_ERR_STATE_IN_USE;
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_E_RM);
	HAS(cl, "freeing the VA reservation failed (RM status");
	CHECK_EQ(failed(cl), 1);
	M.fail_nr = NV_ESC_RM_FREE;
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_E_IO);
	CHECK_EQ(failed(cl), 2);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(cl);
	/* the older of two reservations released first */
	cl = client(0);
	va = reserve(cl, 1 * MiB, 0);
	CHECK(reserve(cl, 1 * MiB, 0) != 0);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	nvrm_client_close(cl);
	/* a release refused while the client closes leaves no record behind:
	 * the round leaves on the heap what a round with no refusal leaves */
	(void)close_round(0);
	CHECK_EQ(close_round(1), close_round(0));
	/* a release refused while the client closes, with another reservation
	 * behind it: the record that is forgotten leaves the backend's list
	 * first, so the release of the other one walks no freed record (the
	 * address sanitizer run of this test is what sees the read) */
	kept = not_freed_explicitly();
	cl = client(0);
	(void)reserve(cl, 1 * MiB, 0);
	(void)reserve(cl, 1 * MiB, 0);
	M.fail_free_n = 1;
	nvrm_client_close(cl);
	M.fail_free_n = 0;
	CHECK_EQ(not_freed_explicitly() - kept, 1);
	/* and the same with the refusal on the older one */
	kept = not_freed_explicitly();
	cl = client(0);
	(void)reserve(cl, 1 * MiB, 0);
	(void)reserve(cl, 1 * MiB, 0);
	M.fail_free_n = 2;
	nvrm_client_close(cl);
	M.fail_free_n = 0;
	CHECK_EQ(not_freed_explicitly() - kept, 1);
	down("reserve");
}

/*
 * The RM places the VA inside its own range, the way NVIDIA's own kernel
 * client has it done.  The low part of a VA space is reserved (0 is always
 * reserved to represent NULL pointers, nvos.h,
 * NV_VASPACE_ALLOCATION_PARAMETERS, "vaBase"), and the RM refuses a fixed
 * address that is not in the range it hands out: that is what the board's
 * RM said about our own request of boot 6 ("virtmemAllocResources: VA Space
 * alloc failed! Status Code: 0x1f Size: 0x400000 RangeLo: 0x0, RangeHi:
 * 0x3fffff"), and the client saw NV_ERR_INSUFFICIENT_RESOURCES (0x1a).
 */
static void
test_reserve_placed(void)
{
	nvrm_va_params p = { 0, 0, 1 * MiB, 0, 0 };
	nvrm_client *cl;
	uint64_t va;

	up();
	/* The RM reported a VA space whose base is 0 and reserves the low part
	 * of it: the address the core picks (0) is not one the RM hands out. */
	M.va_base = 0;
	M.va_low = 0x100000;
	cl = client(0);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	CHECK_EQ(va, 0x100000);		/* the address the RM placed */
	CHECK_EQ(M.last_alloc.offset, va);
	CHECK((M.last_alloc.flags &
	    NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE) == 0);
	CHECK((M.last_alloc.flags & NVOS32_ALLOC_FLAGS_USE_BEGIN_END) != 0);
	CHECK_EQ(M.last_alloc.rangeLo, M.va_base);
	CHECK_EQ(M.last_alloc.rangeHi, M.va_base + M.va_size - 1);
	/* a fixed address inside the range is the caller's own */
	p.bytes = 0x1000;
	p.fixed = 0x200000;
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	CHECK_EQ(va, 0x200000);
	/* a fixed address in the reserved low part is refused */
	p.fixed = 0x1000;
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RM);
	HAS(cl, "NV50_MEMORY_VIRTUAL allocation failed");
	nvrm_client_close(cl);
	down("reserve placed");
}

static void
test_alloc(void)
{
	nvrm_client *cl;
	nvrm_mem *m;

	up();
	cl = client(0);
	/* video memory: location, write-combined, the page size asked for */
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 1 * MiB, 64 * KiB, &m), NVRM_OK);
	CHECK_EQ(M.nvid, 1);
	CHECK_EQ(DRF_VAL(OS32, _ATTR, _COHERENCY, M.last_alloc.attr),
	    NVOS32_ATTR_COHERENCY_WRITE_COMBINE);
	CHECK_EQ(DRF_VAL(OS32, _ATTR, _PAGE_SIZE, M.last_alloc.attr),
	    NVOS32_ATTR_PAGE_SIZE_BIG);
	CHECK_EQ(page_of(m), 64 * KiB);
	CHECK_EQ(info_of(m).place, NVRM_PLACE_VIDMEM);
	nvrm_mem_free(m);
	/* the library's own choice is asked of the RM explicitly */
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 1 * MiB, 0, &m), NVRM_OK);
	CHECK_EQ(DRF_VAL(OS32, _ATTR, _PAGE_SIZE, M.last_alloc.attr),
	    NVOS32_ATTR_PAGE_SIZE_BIG);
	CHECK_EQ(page_of(m), 64 * KiB);
	nvrm_mem_free(m);
	/* huge pages name their size in ATTR2 */
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 4 * MiB, 2 * MiB, &m), NVRM_OK);
	CHECK_EQ(DRF_VAL(OS32, _ATTR2, _PAGE_SIZE_HUGE, M.last_alloc.attr2),
	    NVOS32_ATTR2_PAGE_SIZE_HUGE_2MB);
	CHECK_EQ(page_of(m), 2 * MiB);
	nvrm_mem_free(m);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 512 * MiB, 512 * MiB, &m), NVRM_OK);
	CHECK_EQ(DRF_VAL(OS32, _ATTR2, _PAGE_SIZE_HUGE, M.last_alloc.attr2),
	    NVOS32_ATTR2_PAGE_SIZE_HUGE_512MB);
	CHECK_EQ(page_of(m), 512 * MiB);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	down("alloc");
}

static void
test_alloc_page_writeback(void)
{
	nvrm_client *cl;
	nvrm_mem *m;

	up();
	cl = client(0);
	/* the page size the RM writes back is the one reported */
	M.wb_page = NVOS32_ATTR_PAGE_SIZE_HUGE;
	M.wb_huge = NVOS32_ATTR2_PAGE_SIZE_HUGE_2MB;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 4 * MiB, 64 * KiB, &m), NVRM_OK);
	CHECK_EQ(page_of(m), 2 * MiB);
	nvrm_mem_free(m);
	/* DEFAULT is not the requested size: surface info names the real one. */
	M.wb_page = NVOS32_ATTR_PAGE_SIZE_DEFAULT;
	M.wb_huge = NOVERRIDE;
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_BIG);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m), NVRM_OK);
	CHECK_EQ(page_of(m), 64 * KiB);
	nvrm_mem_free(m);
	/* The surface info names a 4 KiB page: that is the page the object
	 * has. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_4KB);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m), NVRM_OK);
	CHECK_EQ(page_of(m), 4 * KiB);
	nvrm_mem_free(m);
	/* The surface info names a huge page without saying 2 MiB or
	 * 512 MiB: the page every huge-page object has is 2 MiB. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_HUGE);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 4 * MiB, 2 * MiB, &m), NVRM_OK);
	CHECK_EQ(page_of(m), 2 * MiB);
	nvrm_mem_free(m);
	/* Neither the write-back nor the surface info names a size: the RM's
	 * own page-size query does. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT);
	M.page_size = 64 * KiB;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m), NVRM_OK);
	CHECK_EQ(page_of(m), 64 * KiB);
	nvrm_mem_free(m);
	M.surf_attr = NOVERRIDE;
	M.page_size = NOVERRIDE;
	nvrm_client_close(cl);
	down("alloc page writeback");
}

/* The allocation path when the RM's own page-size query is the only answer
 * there is: it is missing, it is refused, it names no size, or it names a
 * size this library cannot use.  Every one of them undoes the allocation. */
static void
test_alloc_page_query(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	int frees;

	up();
	cl = client(0);
	/* the RM writes back no page size: the query is the only answer */
	M.wb_page = NVOS32_ATTR_PAGE_SIZE_DEFAULT;
	M.wb_huge = NOVERRIDE;
	/* An RM without that query names no size either: the allocation is
	 * undone. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT);
	M.no_page_query = 1;
	frees = M.nmine_free;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m),
	    NVRM_E_NOTSUP);
	HAS(cl, "requested 4 KiB page");
	CHECK(m == NULL);
	CHECK_EQ(M.nmine_free, frees + 1);
	M.no_page_query = 0;
	M.page_size = NOVERRIDE;
	/* The page-size query refused: the allocation is undone and the
	 * status is the RM's own. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT);
	M.fail_ctl = NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE;
	M.status_val = NV_ERR_INVALID_OBJECT;
	frees = M.nmine_free;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m), NVRM_E_RM);
	HAS(cl, "GET_MEM_PAGE_SIZE failed");
	CHECK(m == NULL);
	CHECK_EQ(M.nmine_free, frees + 1);
	M.fail_ctl = NOVERRIDE;
	/* If neither answer names a size, the allocation is undone. */
	M.surf_attr = DRF_NUM(OS32, _ATTR, _PAGE_SIZE,
	    NVOS32_ATTR_PAGE_SIZE_DEFAULT);
	frees = M.nmine_free;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m),
	    NVRM_E_NOTSUP);
	HAS(cl, "requested 4 KiB page");
	HAS(cl, "the object was freed");
	HAS(cl, "this RM version cannot be used for that allocation");
	CHECK(strstr(nvrm_client_errmsg(cl), "given back") == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "ask for an explicit") == NULL);
	CHECK(m == NULL);
	CHECK_EQ(M.nmine_free, frees + 1);
	CHECK_EQ(not_freed_explicitly(), 0);
	/* A failed surface-info control keeps its own status and message. */
	M.surf_attr = NOVERRIDE;
	M.fail_ctl = NV0041_CTRL_CMD_GET_SURFACE_INFO;
	M.status_val = NV_ERR_INVALID_OBJECT;
	frees = M.nmine_free;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 4 * KiB, &m),
	    NVRM_E_RM);
	has_surface_error(cl);
	CHECK(m == NULL);
	CHECK_EQ(M.nmine_free, frees + 1);
	CHECK_EQ(not_freed_explicitly(), 0);
	M.surf_attr = NOVERRIDE;
	M.wb_page = M.wb_huge = NOVERRIDE;
	/* a page the table does not have: the object is freed */
	M.wb_page = NVOS32_ATTR_PAGE_SIZE_HUGE;
	M.wb_huge = NVOS32_ATTR2_PAGE_SIZE_HUGE_256GB;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 4 * MiB, 2 * MiB, &m), NVRM_E_NOTSUP);
	HAS(cl, "page size this library does not know");
	CHECK(m == NULL);
	CHECK_EQ(not_freed_explicitly(), 0);
	M.wb_page = M.wb_huge = NOVERRIDE;
	nvrm_client_close(cl);
	down("alloc page query");
}

static void
test_alloc_sysmem(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_balloc ba;
	nvrm_bmem *bm;
	nvrm_bmem_info bi;
	char err[200];
	static char pages[2 * 65536] __attribute__((aligned(65536)));

	up();
	cl = client(0);
	/* system memory: PCI, cached, 4 KiB; an alignment is forced */
	{
		nvrm_mem_params p = { 0, NVRM_MEM_SYSMEM, 0, 0, 8192, 1 * MiB, 0 };

		CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_OK);
	}
	CHECK_EQ(M.nsys, 1);
	CHECK_EQ(DRF_VAL(OS32, _ATTR, _COHERENCY, M.last_alloc.attr),
	    NVOS32_ATTR_COHERENCY_CACHED);
	CHECK((M.last_alloc.flags & NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE) != 0);
	CHECK_EQ(M.last_alloc.alignment, 1 * MiB);
	CHECK_EQ(page_of(m), 4 * KiB);
	CHECK_EQ(info_of(m).cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(m);
	/* refusals */
	M.fail_cls = NV01_MEMORY_LOCAL_USER;
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 1 * MiB, 0, &m), NVRM_E_RM);
	HAS(cl, "video memory allocation failed");
	M.fail_cls = NV01_MEMORY_SYSTEM;
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 1 * MiB, 0, &m), NVRM_E_RM);
	HAS(cl, "system memory allocation failed");
	fail_calloc_at(1);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 1 * MiB, 0, &m), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* a page size the RM interface cannot express (the core lets through
	 * only listed ones; the backend is asked directly) */
	ba = (nvrm_balloc){ NVRM_MEM_VRAM, NVRM_PLACE_VIDMEM, 1 * MiB, 0,
	    128 * KiB };
	CHECK_EQ(nvrm_rm_mem_ops.mem_alloc(cl->bc, &ba, &bm, &bi, err,
	    sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "cannot be asked of the RM") != NULL);
	/* user pages */
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &m), NVRM_OK);
	CHECK_EQ(M.nos, 1);
	CHECK_EQ(info_of(m).place, NVRM_PLACE_SYSMEM);
	nvrm_mem_free(m);
	M.fail_cls = NV01_MEMORY_SYSTEM_OS_DESCRIPTOR;
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &m), NVRM_E_RM);
	HAS(cl, "registering user pages failed");
	fail_calloc_at(1);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &m), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* a free the RM refuses is counted */
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 4096, 0, &m), NVRM_OK);
	M.status_nr = NV_ESC_RM_FREE;
	M.status_val = NV_ERR_STATE_IN_USE;
	nvrm_mem_free(m);
	HAS(cl, "freeing the memory object failed");
	CHECK_EQ(failed(cl), 1);
	CHECK_EQ(not_freed_explicitly(), 1);	/* the refused one */
	nvrm_client_close(cl);
	down("alloc sysmem");
}

/* ---- mappings ------------------------------------------------------------------ */

static void
test_map_gpu(void)
{
	nvrm_client *cl;
	nvrm_mem *v, *s;
	uint64_t va;

	up();
	cl = client(0);
	va = reserve(cl, 16 * MiB, 0);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 1 * MiB, 64 * KiB, &v), NVRM_OK);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 1 * MiB, 0, &s), NVRM_OK);
	/* fixed address, read-write, no snoop for video memory */
	CHECK_EQ(map_gpu(v, va, 0), NVRM_OK);
	CHECK_EQ(M.last46.dmaOffset, va);
	CHECK_EQ(M.last46.length, 1 * MiB);
	CHECK_EQ(DRF_VAL(OS46, _FLAGS, _ACCESS, M.last46.flags),
	    NVOS46_FLAGS_ACCESS_READ_WRITE);
	CHECK_EQ(DRF_VAL(OS46, _FLAGS, _CACHE_SNOOP, M.last46.flags),
	    NVOS46_FLAGS_CACHE_SNOOP_DISABLE);
	/* read-only, snooped for system memory */
	CHECK_EQ(map_gpu(s, va + 2 * MiB, NVRM_MAP_READ_ONLY), NVRM_OK);
	CHECK_EQ(DRF_VAL(OS46, _FLAGS, _ACCESS, M.last46.flags),
	    NVOS46_FLAGS_ACCESS_READ_ONLY);
	CHECK_EQ(DRF_VAL(OS46, _FLAGS, _CACHE_SNOOP, M.last46.flags),
	    NVOS46_FLAGS_CACHE_SNOOP_ENABLE);
	/* refused by the RM, or the call fails */
	M.status_nr = NV_ESC_RM_MAP_MEMORY_DMA;
	M.status_val = NV_ERR_INVALID_OFFSET;
	CHECK_EQ(map_gpu(s, va + 4 * MiB, 0), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_MAP_MEMORY_DMA failed (RM status");
	M.fail_nr = NV_ESC_RM_MAP_MEMORY_DMA;
	CHECK_EQ(map_gpu(s, va + 4 * MiB, 0), NVRM_E_IO);
	/* an unmap the RM refuses, or whose call fails: the mapping stays */
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY_DMA;
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_unmap_gpu(v, va), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_UNMAP_MEMORY_DMA failed (RM status");
	M.fail_nr = NV_ESC_RM_UNMAP_MEMORY_DMA;
	CHECK_EQ(nvrm_mem_unmap_gpu(v, va), NVRM_E_IO);
	CHECK_EQ(failed(cl), 2);
	CHECK_EQ(nvrm_mem_unmap_gpu(v, va), NVRM_OK);
	CHECK_EQ(M.nunmapdma, 2);	/* the refused one and this one */
	nvrm_mem_free(v);
	nvrm_mem_free(s);	/* takes its mapping with it */
	CHECK_EQ(M.nunmapdma, 3);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(cl);
	down("map gpu");
}

static void
test_map_cpu(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	void *p;
	uint32_t v = 0x12345678, back = 0;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_OK);
	CHECK_EQ(M.nmapmem, 1);
	CHECK_EQ(nvrm_mem_write(m, 128, &v, sizeof(v)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 128, &back, sizeof(back)), NVRM_OK);
	CHECK_EQ(back, v);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(M.nunmapmem, 1);
	/* read-only, and write-only */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_WRITE, &p), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(m, 0, &v, sizeof(v)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 0, &back, sizeof(back)), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	/* the RM refuses the mapping, or the call fails */
	M.status_nr = NV_ESC_RM_MAP_MEMORY;
	M.status_val = NV_ERR_INVALID_ARGUMENT;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_MAP_MEMORY failed (RM status");
	M.fail_nr = NV_ESC_RM_MAP_MEMORY;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_IO);
	/* the RM side mapped but the mmap(2) fails: the RM side is undone,
	 * and the mmap error is the one reported.  A mapping of system
	 * memory is made on the control device, so that is the node that
	 * cannot be mapped here. */
	M.ctl_dev_null = 1;
	nvrm_client_close(cl);
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	M.nunmapmem = 0;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	CHECK_EQ(M.nunmapmem, 1);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;	/* the undo refused too */
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	M.ctl_dev_null = 0;
	nvrm_client_close(cl);
	/* and the same for a mapping of video memory, which is made on the
	 * device node */
	M.map_dev_null = 1;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 0, &m), NVRM_OK);
	M.nunmapmem = 0;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	CHECK_EQ(M.nunmapmem, 1);
	M.map_dev_null = 0;
	nvrm_client_close(cl);
	/* an unmap the RM refuses, or whose call fails */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_UNMAP_MEMORY failed (RM status");
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_IO);
	CHECK_EQ(failed(cl), 2);
	nvrm_mem_free(m);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(cl);
	down("map cpu");
}

/*
 * The request the RM refused on the GPU: a CPU mapping of system memory
 * named on the GPU's device node.  The RM maps the memory, the OS layer then
 * refuses to keep the mapping on that file, so the RM undoes the map and
 * answers NV_ERR_INVALID_ARGUMENT (0x1f).  A mapping of system memory
 * belongs to the control device; a mapping of video memory belongs to the
 * device node.
 */
static void
test_map_cpu_kind(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	void *p;
	nv_ioctl_nvos33_parameters_with_fd mp;
	int devfd, maps;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	/* The exact request RM rejected, sent by hand. */
	devfd = m_open("/dev/nvidia1", O_RDWR);
	CHECK(devfd >= 0);
	memset(&mp, 0, sizeof(mp));
	mp.params.hClient = CLIENT;
	mp.params.hDevice = S[sess_index(M.session_fd)].device;
	mp.params.hMemory = nvrm_rmm_handle(m->b);
	mp.params.length = 64 * KiB;
	mp.fd = devfd;
	CHECK_EQ(m_ioctl(M.session_fd, IOC_MAP_MEMORY_T, &mp), 0);
	CHECK_EQ(mp.params.status, NV_ERR_INVALID_ARGUMENT);
	CHECK_EQ(M.nmapmem, 1);		/* the RM mapped it */
	CHECK_EQ(M.nunmapmem, 1);	/* and undid the map */
	/* The library's own mapping of the same object: the control device. */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p),
	    NVRM_OK);
	CHECK_EQ(M.nmapmem, 2);
	CHECK_EQ(M.nmaps, 1);
	CHECK(is_ctl_fd(M.maps[0].fd));
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	nvrm_mem_free(m);
	/* A mapping of video memory is made on the device node. */
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p),
	    NVRM_OK);
	CHECK_EQ(M.nmapmem, 3);
	CHECK_EQ(M.nmaps, 2);
	CHECK(!is_ctl_fd(M.maps[1].fd));
	/* The RM refuses the other way round as well: video memory named on
	 * the control device. */
	memset(&mp, 0, sizeof(mp));
	mp.params.hClient = CLIENT;
	mp.params.hDevice = S[sess_index(M.session_fd)].device;
	mp.params.hMemory = nvrm_rmm_handle(m->b);
	mp.params.length = 64 * KiB;
	mp.fd = M.session_fd;
	maps = M.nmaps;
	CHECK_EQ(m_ioctl(M.session_fd, IOC_MAP_MEMORY_T, &mp), 0);
	CHECK_EQ(mp.params.status, NV_ERR_INVALID_ARGUMENT);
	CHECK_EQ(M.nmaps, maps);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	down("map cpu kind");
}

/* ---- sharing ------------------------------------------------------------------- */

/* An import as the scripted RM answers it: the surface info names the
 * attribute, the space and the size of the import, and the RM's own query
 * for the page size answers with the page given here (NOVERRIDE: with the
 * page size the object was allocated with). */
static int
import_with(nvrm_client *b, int fd, NvU32 attr, NvU32 space, uint64_t size,
    uint64_t page, nvrm_mem **im)
{
	M.surf_attr = attr;
	M.surf_space = space;
	M.surf_size = size;
	M.page_size = page;
	*im = NULL;
	return (nvrm_mem_import_fd(b, fd, im));
}

#define ATTR(page, coh)	(DRF_NUM(OS32, _ATTR, _PAGE_SIZE, (page)) | \
			 DRF_NUM(OS32, _ATTR, _COHERENCY, (coh)))
#define VID	NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_VIDMEM
#define SYSM	NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_SYSMEM

/* #lizard forgives -- one scripted scenario, steps share state; split tracked as DEBT on #2419 */
static void
test_share(void)
{
	nvrm_client *a, *b;
	nvrm_mem *m, *im;
	nvrm_mem_info mi;
	int fd, npagesize;

	up();
	a = client(0);
	b = client(NVRM_OPEN_ALLOW_MAP);
	im = NULL;
	CHECK_EQ(alloc(a, NVRM_MEM_VRAM, 1 * MiB, 64 * KiB, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK_EQ(M.nexport, 1);
	/* as the RM reports it: size, page size, place.  The page size of an
	 * imported object is the one the RM's own query answers; the surface
	 * info of an import names the import, not the pages. */
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	CHECK_EQ(M.nimport, 1);
	CHECK_EQ(M.nsurf, 1);
	CHECK_EQ(M.npagesize, 1);
	mi = im != NULL ? info_of(im) : (nvrm_mem_info){ 0 };
	CHECK_EQ(mi.kind, NVRM_MEM_IMPORTED);
	CHECK_EQ(mi.bytes, 1 * MiB);
	CHECK_EQ(mi.page_size, 64 * KiB);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	if (im != NULL)
		nvrm_mem_free(im);
	/* an RM without the page-size query: the import is refused, and the
	 * refusal says the query is the missing part */
	M.no_page_query = 1;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOTSUP);
	HAS(b, "does not support NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE");
	CHECK(im == NULL);
	M.no_page_query = 0;
	/* the page-size query refused: the import keeps its own status */
	M.fail_ctl = NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE;
	M.status_val = NV_ERR_INVALID_OBJECT;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	HAS(b, "GET_MEM_PAGE_SIZE failed");
	CHECK(im == NULL);
	M.fail_ctl = NOVERRIDE;
	/* a page size the library does not know: the import is refused, and
	 * the refusal says which size was reported */
	M.page_size = 256ULL << 20;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOTSUP);
	HAS(b, "reported an unsupported page size");
	HAS(b, "268435456");
	CHECK(im == NULL);
	M.page_size = NOVERRIDE;
	/* the query is the authority: the surface info of the import says
	 * 4 KiB and the query answers 64 KiB, so the import has 64 KiB and
	 * the query was asked */
	M.surf_attr = ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1);
	M.page_size = 64 * KiB;
	npagesize = M.npagesize;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	CHECK_EQ(M.npagesize, npagesize + 1);
	CHECK_EQ(info_of(im).page_size, 64 * KiB);
	nvrm_mem_free(im);
	M.surf_attr = M.surf_space = NOVERRIDE;
	M.page_size = NOVERRIDE;
	/* page sizes: the query answers them.  4 KiB, and a huge page of
	 * 2 MiB. */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1), VID, 0,
	    4 * KiB, &im), NVRM_OK);
	CHECK_EQ(info_of(im).page_size, 4 * KiB);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_HUGE, 1), VID,
	    6 * MiB, 2 * MiB, &im), NVRM_OK);
	CHECK_EQ(info_of(im).page_size, 2 * MiB);
	nvrm_mem_free(im);
	/* a huge page of 512 MiB: the query answers it and the import has
	 * it, so a mapping that does not fit such a page is the RM's to
	 * refuse */
	npagesize = M.npagesize;
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_HUGE, 1), VID,
	    1024 * MiB, 512 * MiB, &im), NVRM_OK);
	CHECK_EQ(M.npagesize, npagesize + 1);
	CHECK_EQ(info_of(im).page_size, 512 * MiB);
	nvrm_mem_free(im);
	/* no page size named: refused, and the imported handle freed */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_DEFAULT, 1), VID,
	    0, 0, &im), NVRM_E_NOTSUP);
	HAS(b, "did not report a page size");
	CHECK(im == NULL);
	/* system memory: the CPU attribute follows the coherency the RM keeps */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_CACHED), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_BACK), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_COMBINE), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_WC);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_UNCACHED), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_DEVICE);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_THROUGH), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_DEVICE);
	nvrm_mem_free(im);
	/* neither video nor system memory */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1),
	    NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_FABRIC, 0, NOVERRIDE,
	    &im), NVRM_E_RM);
	HAS(b, "neither video nor system memory");
	M.surf_attr = M.surf_space = NOVERRIDE;
	M.surf_size = 0;
	/* the surface info refused: the import is undone */
	M.fail_ctl = NV0041_CTRL_CMD_GET_SURFACE_INFO;
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	has_surface_error(b);
	/* the import refused, and allocation failures */
	M.fail_ctl = NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	HAS(b, "IMPORT_OBJECT_FROM_FD failed");
	fail_calloc_at(1);
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOMEM);
	fail_calloc_at(0);
	close(fd);
	/* the export refused */
	M.fail_ctl = NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD;
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_RM);
	HAS(a, "EXPORT_OBJECT_TO_FD failed");
	nvrm_mem_free(m);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(a);
	nvrm_client_close(b);
	down("share");
}

/* ---- fork ---------------------------------------------------------------------- */

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

/* A forked child shares the descriptor, and with it the RM client: every
 * call that would act on it is refused; releases stay local to the child. */
static void
test_fork_child(void)
{
	nvrm_client *cl, *cl2;
	NVOS00_PARAMETERS parent_free;
	nvrm_mem *m, *m2, *x;
	nvrm_va_params vp = { 0, 0, 1 * MiB, 0, 0 };
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	nvrm_gpu_map_params gp;
	static char pages[65536] __attribute__((aligned(65536)));
	uint64_t va, va2;
	int fd, frees, opens, parent_fd, munmaps;
	void *p;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	va = reserve(cl, 2 * MiB, 0);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(map_gpu(m, va, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	/* Leave a second client's memory and reservation for the close loops. */
	cl2 = client(0);
	parent_fd = M.session_fd;
	(void)reserve(cl2, 2 * MiB, 0);
	CHECK_EQ(alloc(cl2, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m2), NVRM_OK);
	frees = M.nmine_free;
	opens = M.open_calls;
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_va_reserve(cl, &vp, &va2), NVRM_E_DENIED);
	HAS(cl, "fork() child");
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &x), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &x), NVRM_E_DENIED);
	gp = (nvrm_gpu_map_params){ 0, 0, va + 1 * MiB, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_import_fd(cl, 0, &x), NVRM_E_DENIED);
	munmaps = M.nmunmap;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(M.nmunmap, munmaps + 1); /* the child's own mapping is removed */
	CHECK_EQ(M.nunmapmem, 0);	/* but the parent's RM mapping is not */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_OK);
	nvrm_mem_free(m);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(failed(cl), 0);
	CHECK_EQ(M.nmine_free, frees);	/* the child freed nothing */
	CHECK_EQ(M.nunmapdma, 0);
	CHECK_EQ(M.nunmapmem, 0);
	/* The core refuses every create/act call before desc_open: the child
	 * makes no descriptor open, whether from a spare or directly. */
	CHECK_EQ(M.open_calls, opens);
	/* Closing another child client releases its records without an RM free. */
	nvrm_client_close(cl2);
	CHECK_EQ(M.nmine_free, frees);
	CHECK_EQ(M.nunmapdma, 0);
	CHECK_EQ(M.nunmapmem, 0);
	/* This in-process simulation must also close the second RM session as
	 * its parent; a real fork parent still has its own client core. */
	nvrm_getpid_hook = NULL;
	/* The second session's client must still be there: the child close
	 * freed none of it, so the hand free below frees it and not nothing. */
	CHECK(live_in_session(parent_fd) > 0);
	memset(&parent_free, 0, sizeof(parent_free));
	parent_free.hObjectOld = CLIENT;
	CHECK_EQ(m_ioctl(parent_fd, IOC_RM_FREE, &parent_free), 0);
	CHECK_EQ(live_in_session(parent_fd), 0);
	nvrm_client_close(cl);
	down("fork child");
}

/* ---- the channel backend ------------------------------------------------- */

/* The GPFIFO control words of the channel, in the userd page, and the
 * doorbell, in the usermode page. */
#define GP_GET_OFF	0x88
#define GP_PUT_OFF	0x8c
#define DOORBELL_OFF	0x90

/* The descriptor a CPU mapping was made on: the test maps it too, as the
 * GPU would. */
static int
map_fd(NvHandle h)
{
	int i;

	for (i = 0; i < M.nmaps; i++)
		if (M.maps[i].h == h)
			return (M.maps[i].fd);
	return (-1);
}

/* The test's own mapping of a page the model was given. */
static void *
map_page(NvHandle h, size_t len)
{
	int fd = map_fd(h);
	void *p;

	if (fd < 0) {
		bad("no descriptor was given for the mapping");
		return (NULL);
	}
	p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		bad("cannot map the page the model was given");
		return (NULL);
	}
	return (p);
}

/* The work submit token the RM issues: the RM writes it into the channel's
 * error notifier, in the notification slot the RM names
 * NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN, and the client
 * reads it from there before every kickoff.  The token the RM returned when
 * the channel was made is the first one only. */
static void
set_token(void *notif, uint32_t token)
{
	volatile NvNotification *n = notif;

	n[NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN].info32 =
	    (NvV32)token;
}

/* The handle of the ring: the client's memory object of the ring's size. */
static NvHandle
ring_handle(int fd, uint64_t bytes)
{
	int i;

	for (i = 0; i < M.n; i++)
		if (M.o[i].fd == fd && M.o[i].live &&
		    M.o[i].cls == NV01_MEMORY_SYSTEM && M.o[i].size == bytes)
			return (M.o[i].h);
	return (0);
}

/* The objects of a class the model made. */
static int
count_class(uint32_t cls)
{
	int i, n = 0;

	for (i = 0; i < M.n; i++)
		if (M.o[i].cls == cls)
			n++;
	return (n);
}

/* The parameters of a channel with the compute engine. */
static const nvrm_chan_params p_compute = { 0, NVRM_ENG_COMPUTE, 0, 0 };

/* A channel with one engine: the compute engine. */
static nvrm_chan *
make_chan(nvrm_client *cl, uint32_t engines)
{
	nvrm_chan_params p = { 0, engines, 0, 0 };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	return (ch);
}

static void
test_chan_create(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the channel's own pages (userd, error notifier) ask the RM for the
	 * pitch layout and no compression: what the backend sends is the
	 * defaults, not what the stack held */
	CHECK(M.npage_attr >= 2);
	for (unsigned i = 0; i < 2 && i < M.npage_attr; i++) {
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _FORMAT, M.page_attr[i]),
		    NVOS32_ATTR_FORMAT_PITCH);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _COMPR, M.page_attr[i]),
		    NVOS32_ATTR_COMPR_NONE);
	}
	/* the group names the graphics engine of the runlist */
	CHECK_EQ(M.tsg_engine, NV2080_ENGINE_TYPE_GRAPHICS);
	/* the classes bound: the channel and the compute engine */
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	CHECK_EQ(M.eng_cls[1], CLS_COMPUTE_B);
	CHECK_EQ(M.chan_entries, NVRM_CHAN_ENTRIES_DEFAULT);
	/* the group was enabled */
	CHECK_EQ(M.sched_enable, NV_TRUE);
	/* the information reports exactly the granted classes */
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.engines, NVRM_ENG_COMPUTE);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_GRAPHICS);
	CHECK_EQ(info.entries, NVRM_CHAN_ENTRIES_DEFAULT);
	CHECK_EQ(info.cls_gpfifo, CLS_GPFIFO_B);
	CHECK_EQ(info.subch_class[0], 0);
	CHECK_EQ(info.subch_class[1], CLS_COMPUTE_B);
	CHECK_EQ(info.subch_class[2], 0);
	CHECK_EQ(info.subch_class[3], 0);
	CHECK_EQ(info.subch_class[4], 0);
	/* the backend adds no escape to the session */
	CHECK(session_allows(fd, IOC_MAP_MEMORY_T));
	CHECK(session_allows(fd, IOC_UNMAP_MEMORY_T));
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the device, the VA space, the
	 * subdevice and the usermode object */
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan create");
}

/*
 * The RM's answer to a channel allocation with these parameters: the
 * request is made as the library would make it, with the parameters the
 * caller wants the RM to judge.
 */
static NvU32
chan_alloc_refused(int fd, const NV_CHANNEL_ALLOC_PARAMS *a)
{
	NVOS21_PARAMETERS p;

	memset(&p, 0, sizeof(p));
	p.hRoot = CLIENT;
	p.hObjectParent = M.tsg_h;
	p.hObjectNew = 0xd1a0ffff;
	p.hClass = M.chan_cls;
	p.pAllocParms = NV_PTR_TO_NvP64(a);
	p.paramsSize = sizeof(*a);
	(void)m_ioctl(fd, NV_ESC_RM_ALLOC, &p);
	return (p.status);
}

/*
 * The parameters the RM is given for a channel: the ones the RM's own rules
 * ask for, and the refusal of the ones they refuse.  The old parameters (a
 * channel that names a VA space) are what a live driver refused with
 * NV_ERR_INVALID_ARGUMENT.
 */
static void
test_chan_params(void)
{
	NV_CHANNEL_ALLOC_PARAMS a;
	nvrm_chan_params pc = { 0, NVRM_ENG_COPY, 0, 0 };
	nvrm_chan_alloc al = { 0 };
	nvrm_client *cl;
	nvrm_chan *ch, *ch2 = NULL;
	int fd, live_before;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	/* a client that submitted no channel allocation is told so: the
	 * answer is not the same as "the RM was given zeros" */
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOENT);
	CHECK(strstr(nvrm_client_errmsg(cl), "submitted no channel allocation")
	    != NULL);
	/* the structure is left as the caller had it */
	CHECK_EQ(al.size, 0);
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	CHECK(ch != NULL);
	live_before = live_in_session(fd);
	/* the parameters the library sent */
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.h_vaspace, 0);
	CHECK(al.gp_fifo_offset != 0);	/* the GPU address of the ring */
	CHECK_EQ(al.gp_fifo_entries, NVRM_CHAN_ENTRIES_DEFAULT);
	CHECK_EQ(al.h_userd_memory[0], M.chan_userd);
	CHECK_EQ(al.h_object_error, M.chan_notif);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_GRAPHICS);
	CHECK_EQ(al.flags, 0);
	CHECK_EQ(al.h_context_share, 0);
	CHECK_EQ(al.userd_offset[0], 0);
	CHECK_EQ(al.size, sizeof(al));

	/* the RM refuses a channel that names a VA space */
	memset(&a, 0, sizeof(a));
	a.hObjectError = M.chan_notif;
	a.gpFifoEntries = NVRM_CHAN_ENTRIES_DEFAULT;
	a.hVASpace = S[sess_index(fd)].vaspace;
	a.hUserdMemory[0] = M.chan_userd;
	a.engineType = NV2080_ENGINE_TYPE_GRAPHICS;
	CHECK_EQ(chan_alloc_refused(fd, &a), NV_ERR_INVALID_ARGUMENT);

	/* the RM refuses a channel whose engine is not the engine of its
	 * group */
	memset(&a, 0, sizeof(a));
	a.hObjectError = M.chan_notif;
	a.gpFifoEntries = NVRM_CHAN_ENTRIES_DEFAULT;
	a.hUserdMemory[0] = M.chan_userd;
	a.engineType = NV2080_ENGINE_TYPE_COPY0;
	CHECK_EQ(chan_alloc_refused(fd, &a), NV_ERR_INVALID_ARGUMENT);

	/* The RM refuses an allocation the library made: the parameters the
	 * RM was given are still reported, so the boot log says what the RM
	 * saw (a regression that records them only after the RM took them
	 * would lose exactly this). */
	M.refuse_chan = 1;
	CHECK(nvrm_chan_create(cl, &pc, &ch2) != NVRM_OK);
	CHECK(ch2 == NULL);
	M.refuse_chan = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_COPY0);
	CHECK_EQ(al.h_vaspace, 0);
	CHECK_EQ(al.gp_fifo_entries, NVRM_CHAN_ENTRIES_DEFAULT);

	/* A create that fails before the allocation reaches the RM submits
	 * nothing: the parameters of the last request the RM did get are
	 * still the ones reported. */
	M.fail_cls = CLS_GROUP;
	ch2 = NULL;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch2) != NVRM_OK);
	CHECK(ch2 == NULL);
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_COPY0);

	/* the refused allocations left the channel alone */
	CHECK_EQ(live_in_session(fd), live_before);
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the device, the VA space, the
	 * subdevice and the usermode object */
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);

	/* A client whose first create fails before the allocation submits
	 * nothing: the getter says so, and it does not answer with a zeroed
	 * structure that reads like "the RM was given zeros". */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	M.fail_cls = CLS_GROUP;
	ch = NULL;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOENT);
	nvrm_client_close(cl);
	down("chan params");
}

static void
test_chan_copy(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COPY);
	/* a copy runlist: the group names the copy engine */
	CHECK_EQ(M.tsg_engine, NV2080_ENGINE_TYPE_COPY0);
	CHECK_EQ(M.eng_cls[4], CLS_COPY);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_COPY);
	CHECK_EQ(info.subch_class[4], CLS_COPY);
	CHECK_EQ(info.subch_class[1], 0);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan copy");
}

static void
test_chan_engines(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_3D | NVRM_ENG_COMPUTE |
	    NVRM_ENG_I2M | NVRM_ENG_2D, 0, 0 };
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	/* one engine object per engine of the mask, in the subchannel
	 * order of the RM */
	CHECK_EQ(M.eng_cls[0], CLS_3D);
	CHECK_EQ(M.eng_cls[1], CLS_COMPUTE_B);
	CHECK_EQ(M.eng_cls[2], CLS_I2M);
	CHECK_EQ(M.eng_cls[3], CLS_2D);
	CHECK_EQ(M.eng_cls[4], 0);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.subch_class[0], CLS_3D);
	CHECK_EQ(info.subch_class[1], CLS_COMPUTE_B);
	CHECK_EQ(info.subch_class[2], CLS_I2M);
	CHECK_EQ(info.subch_class[3], CLS_2D);
	CHECK_EQ(info.subch_class[4], 0);
	nvrm_chan_destroy(ch);
	/* the copy class is not bound on a graphics runlist: the backend
	 * does not do that pairing */
	p.engines = NVRM_ENG_3D | NVRM_ENG_COPY;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan engines");
}

static void
test_chan_submit(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status st = { 0 };
	volatile uint32_t *userd, *um;
	volatile NvNotification *notif;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the pages the GPU sees: the userd page and the usermode page */
	userd = map_page(M.chan_userd, 4096);
	um = map_page(M.um_h, 65536);
	notif = map_page(M.chan_notif, 4096);
	CHECK(userd != NULL && um != NULL && notif != NULL);
	/* the RM wrote the token it issued into the notifier */
	set_token(notif, M.token);
	/* the submit publishes the put offset and rings the doorbell */
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(sr.accepted, 1);
	CHECK_EQ(sr.point, 1);
	CHECK_EQ(userd[GP_PUT_OFF / 4], 2);
	CHECK_EQ(um[DOORBELL_OFF / 4], M.token);
	/* the channel reports the put offset it published */
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	CHECK_EQ(st.gp_put, 2);
	CHECK_EQ(st.gp_get, 0);
	CHECK_EQ(st.submitted, 1);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan submit");
}

/* The doorbell must carry the token the RM has issued NOW.  The token the
 * RM returned when the channel was made is the first one only: the RM
 * issues a new token every time the channel has taken one, and a doorbell
 * rung with a spent token does not start new work, so the second
 * submission of a channel would never be picked up.  The RM writes each
 * token it issues into the channel's error notifier, and the client reads
 * it from there before every kickoff. */
static void
test_chan_token(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	volatile uint32_t *um;
	volatile NvNotification *notif;
	uint32_t first, second;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	um = map_page(M.um_h, 65536);
	notif = map_page(M.chan_notif, 4096);
	CHECK(um != NULL && notif != NULL);
	/* the token the RM issued for the channel */
	first = M.token;
	set_token(notif, first);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(um[DOORBELL_OFF / 4], first);
	/* the RM issues the next token when the channel has taken the first
	 * one: it writes it into the notifier */
	second = first + 0x1000;
	set_token(notif, second);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(sr.point, 2);
	/* the doorbell carries the token the RM has issued now */
	CHECK_EQ(um[DOORBELL_OFF / 4], second);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan token");
}

static void
test_chan_wait(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	volatile uint32_t *userd;
	volatile uint64_t *sem;
	void *ring;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	userd = map_page(M.chan_userd, 4096);
	ring = map_page(ring_handle(fd, NVRM_CHAN_BYTES(M.want_entries)),
	    NVRM_CHAN_BYTES(M.want_entries));
	CHECK(userd != NULL && ring != NULL);
	sem = (volatile uint64_t *)((char *)ring +
	    NVRM_CHAN_SEM_OFF(M.want_entries));
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	/* the GPU fetched the entry: the get offset moves */
	userd[GP_GET_OFF / 4] = 1;
	/* the progress semaphore did not: the wait times out */
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_E_TIMEOUT);
	/* the semaphore reaches the point: the wait is satisfied */
	*sem = 1;
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_OK);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan wait");
}

static void
test_chan_error(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status st = { 0 };
	volatile NvNotification *notif;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	notif = map_page(M.chan_notif, 4096);
	CHECK(notif != NULL);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	/* the RM writes the error in the notifier: the channel is dead */
	notif->status = 0x1234;
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_E_LOST);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, 0x1234);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan error");
}

static void
test_chan_class(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd, i;

	up();
	/* the device lists no class of ours */
	M.nclasses = 1;
	M.classes[0] = 0x2080;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "class for gpfifo not in the "
	    "class list") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the channel's class is there, the 3D engine's is not */
	M.nclasses = 1;
	M.classes[0] = CLS_GPFIFO_B;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	p.engines = NVRM_ENG_3D | NVRM_ENG_COMPUTE;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "class for 3D not in the class "
	    "list") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the second candidate of the channel's class is used when the
	 * first is not listed */
	M.nclasses = 2;
	M.classes[0] = CLS_GPFIFO_A;
	M.classes[1] = CLS_COMPUTE_B;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	p.engines = NVRM_ENG_COMPUTE;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_A);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);

	/* a device with more classes than the library keeps */
	M.nclasses = CLS_MAX;
	/* Time: O(the classes of the device).  Space: O(1). */
	for (i = 0; i < (int)CLS_MAX; i++)
		M.classes[i] = 0x2080;
	M.classes[0] = CLS_GPFIFO_B;
	M.classes[1] = CLS_COMPUTE_B;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	down("chan class");
}

/* The device lists more classes than the first 64 entries: the channel's
 * class is among them, and the backend must find it there. */
static void
test_chan_class_long(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	CHECK_EQ(M.nclasses, 126);
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK(ch != NULL);
	/* the first of the two candidates the device lists */
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	down("chan class long");
}

/* A device that lists more classes than the class-list control holds is
 * refused, by name and with both numbers: the list is never cut. */
static void
test_chan_class_over(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	char want[128];

	up();
	/* the RM claims more classes than its own control holds */
	M.nclasses = 500;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	snprintf(want, sizeof(want), "the device lists %u classes, the most "
	    "the library holds is %d", 500, CLS_MAX);
	CHECK(strstr(nvrm_client_errmsg(cl), want) != NULL);
	nvrm_client_close(cl);
	down("chan class over");
}

static void
test_chan_alloc_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int before, fd, n, total;

	up();
	/* one create: count the allocations it makes */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	before = live_in_session(fd);
	n = sess_nalloc(fd);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	total = sess_nalloc(fd) - n;
	/* the core's VA reservation and its ring, then the subdevice, the
	 * usermode, two pages, the group, the channel and the engine */
	CHECK_EQ(total, 9);
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the subdevice and the usermode
	 * object */
	CHECK_EQ(live_in_session(fd), before + 2);
	nvrm_client_close(cl);

	/* every allocation of a create can fail: the create is refused and
	 * nothing is left behind */
	/* Time: O(the allocations of a create).  Space: O(1). */
	for (n = 1; n <= total; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		fd = M.session_fd;
		before = live_in_session(fd);
		M.fail_alloc_n = sess_nalloc(fd) + n;
		CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
		CHECK(ch == NULL);
		CHECK_EQ(live_in_session(fd), before);
		M.fail_alloc_n = 0;
		nvrm_client_close(cl);
	}
	down("chan alloc fail");
}

static void
test_chan_ctl_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	/* the controls of a create: the class list, the work submit token
	 * and the schedule */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 2;	/* the token */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "WORK_SUBMIT_TOKEN") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 3;	/* the schedule */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "GPFIFO_SCHEDULE") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the class list itself fails */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 1;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "GET_CLASSLIST") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);
	down("chan control fail");
}

/* A create whose descriptor cannot be opened: the create is refused,
 * nothing is left behind, and the message says what failed.  n is the
 * control device the backend opens (0 = the first one).  The channel's
 * pages are in system memory, so their mappings are made on the control
 * device. */
/* The kinds of descriptor the channel backend opens: the control device
 * (a system-memory mapping) and the GPU's own device node (the doorbell
 * page, which is in the GPU's BAR). */
#define DESC_CTL	0
#define DESC_GPU	1

/* A create whose descriptor cannot be opened: the create is refused and
 * nothing is left behind.  n counts the opens of the kind (0 is every one
 * of them), dev is the kind of descriptor, what is the name of the object
 * the failure has to name. */
static void
chan_open_fails(int n, int dev, const char *what, const char *text)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	if (dev == DESC_GPU) {
		if (n == 0)
			M.fail_map_open = 1;
		else
			M.fail_map_open_n = M.map_opens + n;
	} else if (n == 0)
		M.fail_ctl_open = 1;
	else
		M.fail_ctl_open_n = M.ctl_opens + n;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), text) != NULL);
	/* the failure names the object it was doing */
	CHECK(strstr(nvrm_client_errmsg(cl), what) != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.fail_ctl_open = 0;
	M.fail_ctl_open_n = 0;
	M.fail_map_open = 0;
	M.fail_map_open_n = 0;
	nvrm_client_close(cl);
}

/* A create whose mapping fails: the create is refused and nothing is left
 * behind.  n counts the descriptors of the kind, dev is the kind, what is
 * the name of the object the failure has to name. */
static void
chan_mmap_fails(int n, int dev, const char *what, const char *text)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	if (dev == DESC_GPU)
		M.map_dev_null_n = M.map_opens + n;
	else
		M.ctl_dev_null_n = M.ctl_opens + n;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), text) != NULL);
	/* the failure names the object it was doing */
	CHECK(strstr(nvrm_client_errmsg(cl), what) != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.ctl_dev_null_n = 0;
	M.map_dev_null_n = 0;
	nvrm_client_close(cl);
}

static void
test_chan_map_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	/* the RM refuses the CPU mapping: the create is refused */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.status_nr = NV_ESC_RM_MAP_MEMORY;
	M.status_val = NV_ERR_INVALID_ARGUMENT;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NV_ESC_RM_MAP_MEMORY") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.status_nr = -1;
	nvrm_client_close(cl);

	/* the RM refuses the mapping of the usermode page: the create is
	 * refused, and the failure names the object it was doing */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_usermode_map = 1;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NV_ESC_RM_MAP_MEMORY") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "map USERMODE") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.fail_usermode_map = 0;
	nvrm_client_close(cl);

	/* the GPU's device node cannot be opened: the usermode page cannot
	 * be mapped */
	chan_open_fails(0, DESC_GPU, "map USERMODE",
	    "cannot open /dev/nvidia1");
	/* the control device cannot be opened: the userd page cannot be
	 * mapped */
	chan_open_fails(0, DESC_CTL, "map USERD",
	    "cannot open /dev/nvidiactl");
	/* the second control device the backend opens is the one of the
	 * notifier page */
	chan_open_fails(2, DESC_CTL, "map NOTIFIER",
	    "cannot open /dev/nvidiactl");
	/* the mmap of the usermode page fails */
	chan_mmap_fails(1, DESC_GPU, "map USERMODE",
	    "mmap of the device failed");
	/* the mmap of the userd page fails */
	chan_mmap_fails(1, DESC_CTL, "map USERD", "mmap of the device failed");
	/* the mmap of the notifier page fails */
	chan_mmap_fails(2, DESC_CTL, "map NOTIFIER",
	    "mmap of the device failed");
	down("chan map fail");
}

static void
test_chan_free_refused(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the RM refuses the first free: the channel is held */
	M.status_nr = NV_ESC_RM_FREE;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	CHECK_EQ(failed(cl), 1);
	/* the client close forgets the channel: the RM client takes what
	 * is left */
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan free refused");
}


static void
test_chan_free_failures(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int fd, n;

	up();
	/* every free of a destroy can be refused: the channel is held and
	 * the client close forgets it */
	/* Time: O(the frees of a destroy).  Space: O(1). */
	for (n = 1; n <= 4; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		fd = M.session_fd;
		ch = make_chan(cl, NVRM_ENG_COMPUTE);
		M.fail_free_n = sess_nfree(fd) + n;
		nvrm_chan_destroy(ch);
		CHECK_EQ(failed(cl), 1);
		M.fail_free_n = 0;
		nvrm_client_close(cl);
		CHECK_EQ(live_in_session(fd), 0);
	}
	/* the unmap of a page can be refused too */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	CHECK_EQ(failed(cl), 1);
	M.status_nr = -1;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	/* the RM refuses the free of the userd page: the unmap before it
	 * succeeded, so the failure names the free and not the unmap */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.fail_free_h = M.chan_userd;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	/* the message is read before the count: the count's call clears it */
	HAS(cl, "free USERD");
	CHECK(strstr(nvrm_client_errmsg(cl), "unmap USERD") == NULL);
	CHECK_EQ(failed(cl), 1);
	M.fail_free_h = 0;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	/* and the same for the notifier page */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.fail_free_h = M.chan_notif;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	HAS(cl, "free NOTIFIER");
	CHECK(strstr(nvrm_client_errmsg(cl), "unmap NOTIFIER") == NULL);
	CHECK_EQ(failed(cl), 1);
	M.fail_free_h = 0;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan free failures");
}

static void
test_chan_no_memory(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int before, n, rc, total;

	up();
	/* how many allocations a create makes */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	calloc_calls = 0;
	calloc_fail_at = 0;
	CHECK_EQ(nvrm_chan_create(cl, &p_compute, &ch), NVRM_OK);
	total = calloc_calls;
	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);

	/* The record of the backend is the last allocation before it asks
	 * the class list: the first allocation that stops the create
	 * earlier is the one after it. */
	/* Time: O(the allocations of a create).  Space: O(1). */
	for (n = 1; n <= total; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		calloc_calls = 0;
		calloc_fail_at = n;
		before = sess_nctl(M.session_fd);
		rc = nvrm_chan_create(cl, &p_compute, &ch);
		calloc_fail_at = 0;
		if (sess_nctl(M.session_fd) > before) {
			nvrm_client_close(cl);
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		nvrm_client_close(cl);
	}
	CHECK(n <= total);

	/* the record of the backend fails: the create says no memory */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	calloc_calls = 0;
	calloc_fail_at = n - 1;
	CHECK_EQ(nvrm_chan_create(cl, &p_compute, &ch), NVRM_E_NOMEM);
	CHECK(ch == NULL);
	calloc_fail_at = 0;
	nvrm_client_close(cl);
	down("chan no memory");
}

static void
test_chan_two_channels(void)
{
	nvrm_client *cl;
	nvrm_chan *ch, *ch2;
	int after1, fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	after1 = live_in_session(fd);
	/* the second channel of a client: the client keeps its own objects */
	ch2 = make_chan(cl, NVRM_ENG_COMPUTE);
	CHECK(ch != NULL && ch2 != NULL);
	CHECK_EQ(count_class(CLS_USERMODE), 1);
	/* the second channel adds the ring, its VA reservation, the two
	 * pages, the group, the channel and the engine */
	CHECK_EQ(live_in_session(fd), after1 + 7);
	/* a failing second create leaves the client's own objects alone
	 * (the class list is cached, so the token is its first control) */
	M.fail_ctl_n = sess_nctl(fd) + 1;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch2) != NVRM_OK);
	M.fail_ctl_n = 0;
	CHECK_EQ(count_class(CLS_USERMODE), 1);
	CHECK_EQ(live_in_session(fd), after1 + 7);
	nvrm_chan_destroy(ch);
	nvrm_chan_destroy(ch2);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan two channels");
}

static void
test_chan_lazy(void)
{
	nvrm_client *cl;

	up();
	/* a client that never creates a channel has no usermode object */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(count_class(CLS_USERMODE), 0);
	nvrm_client_close(cl);
	CHECK_EQ(count_class(CLS_USERMODE), 0);
	down("chan lazy");
}

static void
test_chan_two_clients(void)
{
	nvrm_client *cl, *cl2;
	nvrm_chan *ch, *ch2;
	int fd, fd2;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	cl2 = client(NVRM_OPEN_ALLOW_MAP);
	fd2 = M.session_fd;
	ch2 = make_chan(cl2, NVRM_ENG_COMPUTE);
	/* each client has a subdevice and a usermode object of its own */
	CHECK_EQ(count_class(CLS_USERMODE), 2);
	CHECK(fd != fd2);
	CHECK(M.um_h != 0);
	nvrm_chan_destroy(ch);
	nvrm_chan_destroy(ch2);
	nvrm_client_close(cl);
	nvrm_client_close(cl2);
	CHECK_EQ(count_class(CLS_USERMODE), 2);
	down("chan two clients");
}

static void test_extended_mem(void);

#define RM_MEM_TESTS(X, N)						\
	X("open", test_open) \
	X("open-fail", test_open_failures) \
	X("reserve", test_reserve) \
	X("reserve", test_reserve_placed) \
	X("alloc", test_alloc) \
	X("alloc-page", test_alloc_page_writeback) \
	X("alloc-page-query", test_alloc_page_query) \
	X("alloc-sysmem", test_alloc_sysmem) \
	X("map-gpu", test_map_gpu) \
	X("map-cpu", test_map_cpu) \
	X("map-cpu-kind", test_map_cpu_kind) \
	X("extended-mem", test_extended_mem) \
	X("share", test_share) \
	X("chan", test_chan_create) \
	X("chan", test_chan_params) \
	X("chan", test_chan_copy) \
	X("chan", test_chan_engines) \
	X("chan", test_chan_submit) \
	X("chan", test_chan_token) \
	X("chan", test_chan_wait) \
	X("chan", test_chan_error) \
	X("chan", test_chan_class) \
	X("chan", test_chan_class_long) \
	X("chan", test_chan_class_over) \
	X("chan", test_chan_alloc_fail) \
	X("chan", test_chan_ctl_fail) \
	X("chan", test_chan_map_fail) \
	X("chan", test_chan_free_refused) \
	X("chan", test_chan_free_failures) \
	X("chan", test_chan_no_memory) \
	X("chan", test_chan_two_channels) \
	X("chan", test_chan_lazy) \
	X("chan", test_chan_two_clients) \
	X("fork", test_fork_child)

T_TABLE(tests, RM_MEM_TESTS);


/* The page kind of the object reaches the RM. */
static void
test_extended_mem_page_kind(nvrm_client *cl, nvrm_mem_params *p)
{
	static const struct {
		uint32_t	pte_kind;
		uint32_t	format;
	} kinds[] = {
		{ NVRM_PTE_KIND_DEFAULT, NVOS32_ATTR_FORMAT_PITCH },
		{ NVRM_PTE_KIND_PITCH, NVOS32_ATTR_FORMAT_PITCH },
		{ NVRM_PTE_KIND_BLOCK_LINEAR, NVOS32_ATTR_FORMAT_BLOCK_LINEAR },
		{ NVRM_PTE_KIND_SWIZZLED, NVOS32_ATTR_FORMAT_SWIZZLED },
	};
	unsigned i;

	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		nvrm_mem *m;

		p->pte_kind = kinds[i].pte_kind;
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _FORMAT, M.last_alloc.attr),
		    kinds[i].format);
		nvrm_mem_free(m);
	}
	p->pte_kind = NVRM_PTE_KIND_DEFAULT;
}

/* The compression of the object reaches the RM.  The last object stays: the
 * handle of it is checked by the caller. */
static void
test_extended_mem_compress(nvrm_client *cl, nvrm_mem_params *p, nvrm_mem **last)
{
	static const struct {
		uint32_t	compress;
		uint32_t	compr;
	} compressions[] = {
		{ NVRM_COMPRESS_NONE, NVOS32_ATTR_COMPR_NONE },
		{ NVRM_COMPRESS_REQUIRED, NVOS32_ATTR_COMPR_REQUIRED },
		{ NVRM_COMPRESS_ANY, NVOS32_ATTR_COMPR_ANY },
	};
	unsigned i, n = sizeof(compressions) / sizeof(compressions[0]);

	for (i = 0; i < n; i++) {
		nvrm_mem *m;

		p->compress = compressions[i].compress;
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _COMPR, M.last_alloc.attr),
		    compressions[i].compr);
		if (i + 1 < n)
			nvrm_mem_free(m);
		else
			*last = m;
	}
}

/* A CPU mapping at a fixed address, and the overmap of a client mapping. */
static void
test_extended_mem_overmap(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	nvrm_mem *m;
	void *area, *a;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	CHECK_EQ((uint64_t)(uintptr_t)a, mp->fixed);
	CHECK_EQ(M.nmapmem, 1);

	/* the overmap: the range stays mapped and the RM forgets the mapping */
	CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_OK);
	CHECK_EQ(M.nunmapmem, 1);
	memset(a, 0x5a, 16);
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	nvrm_mem_free(m);
}

/*
 * The overmap the driver refuses: the range is what it was, and the record
 * of the mapping stays.  The refusal is an ioctl that fails, or an ioctl
 * that answers with a status.
 */
static void
test_extended_mem_overmap_refused(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp, int by_status)
{
	nvrm_mem *m;
	void *area, *a;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	memset(a, 0x5a, 16);
	if (by_status) {
		M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
		M.status_val = NV_ERR_INVALID_OBJECT;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_RM);
		M.status_nr = 0;
	} else {
		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_IO);
		M.fail_nr = 0;
	}
	/* the original mapping is back: the bytes of the object are there */
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	/* and the record of the mapping stays: the range is the object's */
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
	nvrm_mem_free(m);
}

/* The overmap the backend cannot make, and the one it cannot undo. */
static void
test_extended_mem_overmap_backend(nvrm_client *cl, nvrm_mem_params *p)
{
	char err[160];
	int replaced = 0;
	void *scratch;
	nvrm_mem *m;

	/* the anonymous mapping cannot be made */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	{
		nvrm_cmap_info ci = { .fd = -1, .prot = NVRM_CPU_READ,
		    .length = 4096 };

		CHECK_EQ(cl->mops->overmap_cpu(m->b, &ci, (void *)0x1001,
		    &replaced, err, sizeof(err)), NVRM_E_IO);
	}
	CHECK_EQ(replaced, 0);
	nvrm_mem_free(m);

	/* the driver refuses and the original mapping cannot be put back:
	 * the range holds memory that is not the object's any more */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	scratch = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(scratch != MAP_FAILED);
	munmap(scratch, 4096);
	{
		nvrm_cmap_info ci = { .fd = 999, .prot = NVRM_CPU_READ,
		    .length = 4096 };

		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(cl->mops->overmap_cpu(m->b, &ci, scratch,
		    &replaced, err, sizeof(err)), NVRM_E_IO);
		M.fail_nr = 0;
	}
	CHECK_EQ(replaced, 1);
	munmap(scratch, 4096);
	nvrm_mem_free(m);
}

/* A mapping that may only be read, and one that may only be written: the
 * original mapping that is put back has the same protection. */
static void
test_extended_mem_protection(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	static const unsigned prots[] = { NVRM_CPU_READ, NVRM_CPU_WRITE };
	unsigned i;

	for (i = 0; i < 2; i++) {
		nvrm_mem *m;
		void *area, *a;

		area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		CHECK(area != MAP_FAILED);
		munmap(area, 64 * 1024);
		mp->fixed = (uint64_t)(uintptr_t)area;
		mp->prot = prots[i];
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_IO);
		M.fail_nr = 0;
		CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
		nvrm_mem_free(m);
	}
	mp->prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
}

/* A fixed address that is taken is refused: the mapping that is there is
 * not replaced. */
static void
test_extended_mem_fixed_taken(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	nvrm_mem *m, *m3;
	void *area, *a, *a2;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	memset(a, 0x5a, 16);
	/* another object asks for the same address */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m3), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m3, mp, &a2), NVRM_E_BUSY);
	/* an address above the user address space: refused by the kernel for
	 * another reason than an occupied range, so not BUSY */
	{
		uint64_t taken = mp->fixed;

		mp->fixed = 1ULL << 62;
		CHECK_EQ(nvrm_mem_map_cpu_at(m3, mp, &a2), NVRM_E_IO);
		CHECK(strstr(nvrm_client_errmsg(cl), "mmap of the device failed")
		    != NULL);
		mp->fixed = taken;
	}
	/* the mapping that is there keeps its bytes */
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
	nvrm_mem_free(m3);
	nvrm_mem_free(m);
}

/* The page kind, the compression, the handle of the object, a CPU mapping
 * at a fixed address and the overmap of a client mapping. */
static void
test_extended_mem(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL;
	nvrm_mem_params p = { sizeof(p), NVRM_MEM_SYSMEM, 0, 0, 64 * 1024, 0, 0 };
	nvrm_cpu_map_params mp = { sizeof(mp) };

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);

	test_extended_mem_page_kind(cl, &p);
	test_extended_mem_compress(cl, &p, &m);
	/* the handle of the object is the one the RM gave it, and the page
	 * kind reported is the layout the object has: the default is the
	 * pitch layout */
	CHECK(info_of(m).handle != 0);
	CHECK_EQ(info_of(m).pte_kind, NVRM_PTE_KIND_PITCH);
	CHECK_EQ(info_of(m).compress_policy, NVRM_COMPRESS_ANY);
	nvrm_mem_free(m);

	test_extended_mem_overmap(cl, &p, &mp);
	test_extended_mem_overmap_refused(cl, &p, &mp, 0);
	test_extended_mem_overmap_refused(cl, &p, &mp, 1);
	test_extended_mem_overmap_backend(cl, &p);
	test_extended_mem_protection(cl, &p, &mp);
	test_extended_mem_fixed_taken(cl, &p, &mp);

	nvrm_client_close(cl);
	down("extended mem");
}

int
main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	nvrm_rm_set_sys(&mem_sys);
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("rm_mem_test"));
}
