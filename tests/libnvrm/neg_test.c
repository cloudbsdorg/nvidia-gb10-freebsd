/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * neg_test.c - the negative tests of libnvrm (Track #2437): every error
 * return of the core, memory, VA and channel API is driven there, and the
 * test asserts the error code AND that the message the refusal carries
 * names the failing rule.  A branch can be covered without its error being
 * checked: this file is the one that checks the error.  The message is
 * cleared once it has been read, so a later refusal that sets none cannot
 * pass on the text of an earlier one.
 *
 * What it covers, in the order of the library:
 *   - the core (nvrm.c): the enumeration options, a backend that does not
 *     exist, the allocation of the context, and a refresh whose system call
 *     to the driver failed;
 *   - the client, VA, memory and mapping calls: every argument rule with its
 *     own message, and the boundary values (0, SIZE_MAX, a misaligned
 *     address, a wrong kind, a page size the GPU does not list);
 *   - the refusal paths: a client without the mapping right, a fork child,
 *     no spare descriptor left, an object that is already mapped, an export
 *     descriptor that is no export any more;
 *   - the channels: creation, submit, wait, kick and the getters, with a dead
 *     channel and a backend that lacks an operation;
 *   - the names (nvrm_names.c): every error and reason identifier.
 *
 * The RM backend's statuses are driven by rm_test.c and rm_mem_test.c
 * against the scripted kernel.
 * The fake backend stands in for the GPU; no hardware and no driver.
 */
#include <sys/types.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include <nvrm/nvrm_chan.h>
#include "t.h"

#include "fault_calloc.h"

#define DENIED_FORK "this process did not open the client (it is a fork() " \
	"child): it may only release what it holds and close the client"

#define KiB	1024ULL
#define MiB	(1024ULL * KiB)

static nvrm_ctx *ctx;

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

/* Enumerate the fake backend with the given profile. */
static void
setup(const char *profile)
{
	char err[300];
	nvrm_enum_opts o;

	memset(&o, 0, sizeof(o));
	o.backend = "fake";
	setenv("NVRM_FAKE_PROFILE", profile, 1);
	unsetenv("NVRM_FAKE_FAIL");
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
}

static void
teardown(void)
{
	nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_mem_fail_clear();
	nvrm_fake_inject_clear();
}

/* A client of the first GPU; the arguments are the open options. */
static nvrm_client *
open_client(unsigned flags, unsigned map_slots, unsigned export_slots)
{
	nvrm_open_opts o = { .flags = flags, .map_slots = map_slots,
	    .export_slots = export_slots };
	nvrm_client *cl = NULL;
	char err[256];
	int rc;

	rc = nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	return (cl);
}

/* A memory object that must be granted. */
static nvrm_mem *
alloc_mem(nvrm_client *cl, int kind, uint64_t bytes, uint64_t page_size)
{
	nvrm_mem_params p = { .kind = (uint32_t)kind, .bytes = bytes,
	    .page_size = page_size };
	nvrm_mem *m = NULL;
	int rc;

	rc = nvrm_mem_alloc(cl, &p, &m);
	CHECK_EQ(rc, NVRM_OK);
	return (m);
}

/* The message the last refusal on the client carries. */
static int
msg_is(nvrm_client *cl, const char *what)
{
	const char *m = nvrm_client_errmsg(cl);

	if (m != NULL && strstr(m, what) != NULL) {
		cl->errmsg[0] = '\0';
		return (1);
	}
	printf("FAIL message: \"%s\" does not hold \"%s\"\n",
	    m != NULL ? m : "(null)", what);
	return (0);
}

/* ---- the core ------------------------------------------------------------ */

/*
 * The enumeration options: a flag bit the library does not know, a reserved
 * word that is not zero, a backend that does not exist, and the allocation
 * of the context that fails.  Each refusal names itself.
 */
static void
test_core_enumerate_options(void)
{
	nvrm_ctx *c = NULL;
	nvrm_enum_opts o;
	char err[300];
	int rc;

	memset(&o, 0, sizeof(o));
	o.backend = "fake";
	o.flags = 0x8;
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(c == NULL);
	CHECK(strstr(err, "unknown enumeration flags") != NULL);

	memset(&o, 0, sizeof(o));
	o.backend = "fake";
	o.reserved[2] = 1;
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(c == NULL);
	CHECK(strstr(err, "reserved must be zero") != NULL);

	memset(&o, 0, sizeof(o));
	o.backend = "no-such-backend";
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_NOBACKEND);
	CHECK(c == NULL);
	CHECK(strstr(err, "no such backend") != NULL);

	memset(&o, 0, sizeof(o));
	o.backend = "fake";
	fail_calloc_at(1);
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	fail_calloc_at(0);
	CHECK_EQ(rc, NVRM_E_NOMEM);
	CHECK(c == NULL);
	CHECK(strstr(err, "out of memory") != NULL);
}

/*
 * A refresh whose system call to the driver failed is an I/O error, and the
 * reason of the value that failed says so.
 */
static void
test_core_refresh_io(void)
{
	nvrm_device *dev;

	dev = nvrm_device_get(ctx, 0);
	close(nvrm_fake_fd());
	CHECK_EQ(nvrm_device_refresh(dev), NVRM_E_IO);
	CHECK_EQ(nvrm_device_info_get(dev)->gpc_count.reason,
	    NVRM_R_OS_CALL_FAILED);
}

/* ---- the client ---------------------------------------------------------- */

/*
 * The options of a client: the size member, an unknown flag bit and the
 * number of spare descriptors above the limit.  Each refusal names the
 * member that is wrong.
 */
static void
test_client_open_rules(void)
{
	nvrm_open_opts o;
	nvrm_client *cl = NULL;
	char err[300];
	int rc;

	o = (nvrm_open_opts){ 7, 0, 0, 0 };
	rc = nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(cl == NULL);
	CHECK(strstr(err, "nvrm_open_opts has the wrong size") != NULL);

	o = (nvrm_open_opts){ 0, 0x4, 0, 0 };
	rc = nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(cl == NULL);
	CHECK(strstr(err, "unknown open flags") != NULL);

	o = (nvrm_open_opts){ 0, 0, NVRM_SLOTS_MAX + 1, 0 };
	rc = nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(cl == NULL);
	CHECK(strstr(err, "above the limit of 1024 spare descriptors") != NULL);
	CHECK(strstr(err, "map_slots") != NULL);

	o = (nvrm_open_opts){ 0, 0, 0, NVRM_SLOTS_MAX + 1 };
	rc = nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(cl == NULL);
	CHECK(strstr(err, "above the limit of 1024 spare descriptors") != NULL);
	CHECK(strstr(err, "export_slots") != NULL);

	/* no options at all are the defaults */
	cl = NULL;
	rc = nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &cl, err,
	    sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	CHECK(cl != NULL);
	if (cl != NULL)
		nvrm_client_close(cl);
}

/* The two getters that take a structure with a size member. */
static void
test_client_getter_sizes(void)
{
	nvrm_client *cl;
	nvrm_client_stats st;
	nvrm_vaspace_info vi;

	cl = open_client(0, 0, 0);

	memset(&st, 0, sizeof(st));
	st.size = 7;
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_client_stats.size must be 0"));

	memset(&vi, 0, sizeof(vi));
	vi.size = 7;
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_vaspace_info.size must be 0"));

	nvrm_client_close(cl);
}

/* ---- the VA reservations ------------------------------------------------- */

/* Every rule of a reservation, with the message each refusal carries. */
static void
test_va_reserve_rules(void)
{
	nvrm_client *cl;
	nvrm_va_params p;
	uint64_t va = 0;

	cl = open_client(0, 0, 0);

	p = (nvrm_va_params){ 7, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_va_params.size must be 0 or sizeof(nvrm_va_params)"));

	p = (nvrm_va_params){ 0, 0x8, 4096, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "unknown VA flags"));

	p = (nvrm_va_params){ 0, 0, 4096, 3, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the alignment is not a power of two of at least 4 KiB"));

	p = (nvrm_va_params){ 0, 0, 4096, 2048, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the alignment is not a power of two of at least 4 KiB"));

	p = (nvrm_va_params){ 0, 0, 0, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the size is not a multiple of 4 KiB"));

	p = (nvrm_va_params){ 0, 0, 5000, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the size is not a multiple of 4 KiB"));

	p = (nvrm_va_params){ 0, 0, 4096, 65536, 0x10000 + 4096 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the fixed address is not aligned"));

	/* the whole space is too small for the request */
	p = (nvrm_va_params){ 0, 0, 1ULL << 50, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RANGE);
	CHECK(msg_is(cl, "no free range of"));

	nvrm_client_close(cl);
}

/* A release of an address that is not a reservation, and one that is busy. */
static void
test_va_release_rules(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_gpu_map_params gp;
	nvrm_va_params p = { 0, 0, 64 * KiB, 0, 0 };
	uint64_t va = 0;

	cl = open_client(0, 0, 0);

	CHECK_EQ(nvrm_va_release(cl, 0x12345000), NVRM_E_INVAL);
	CHECK(msg_is(cl, "no reservation starts at 0x12345000"));

	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_E_BUSY);
	CHECK(msg_is(cl, "the reservation still has mappings"));

	nvrm_mem_free(m);
	nvrm_client_close(cl);
}

/* ---- the memory objects -------------------------------------------------- */

/* Every rule of an allocation, with the message each refusal carries. */
static void
test_mem_alloc_rules(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL;
	nvrm_mem_params p;

	cl = open_client(0, 0, 0);

	p = (nvrm_mem_params){ 7, NVRM_MEM_VRAM, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_mem_params.size must be 0 or sizeof(nvrm_mem_params)"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_USER, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the kind is not VRAM or SYSMEM"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 1, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "flags and reserved must be zero in this version"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 1, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "flags and reserved must be zero in this version"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 0, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the size is zero"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 3, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the alignment is not a power of two"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 0, 8192 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the page size is not one this GPU supports"));

	/* the size that cannot be rounded up without wrapping */
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, UINT64_MAX, 0, 4096 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the size is too large"));

	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, UINT64_MAX - 100, 0,
	    2 * MiB };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the size is too large"));

	nvrm_client_close(cl);
}

/* Registered pages must be whole host pages. */
static void
test_mem_register_user_rules(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL;
	static char pages[65536] __attribute__((aligned(65536)));

	cl = open_client(0, 0, 0);

	CHECK_EQ(nvrm_mem_register_user(cl, pages + 1, 4096, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the pages are not whole host pages"));

	CHECK_EQ(nvrm_mem_register_user(cl, pages, 4097, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the pages are not whole host pages"));

	CHECK_EQ(nvrm_mem_register_user(cl, pages, 0, &m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the pages are not whole host pages"));

	nvrm_client_close(cl);
}

/* The size member of the object's own description. */
static void
test_mem_info_size(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_mem_info mi;

	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);

	memset(&mi, 0, sizeof(mi));
	mi.size = 7;
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_mem_info.size must be 0 or sizeof(nvrm_mem_info)"));

	nvrm_mem_free(m);
	nvrm_client_close(cl);
}

/* ---- the GPU mappings ---------------------------------------------------- */

/* Every rule of a GPU mapping, with the message each refusal carries. */
static void
test_map_gpu_rules(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *m2;
	nvrm_gpu_map_params gp;
	nvrm_va_params p = { 0, 0, 128 * KiB, 0, 0 };
	uint64_t va = 0;

	cl = open_client(0, 0, 0);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 64 * KiB, 64 * KiB);
	m2 = alloc_mem(cl, NVRM_MEM_VRAM, 64 * KiB, 64 * KiB);

	gp = (nvrm_gpu_map_params){ 7, 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_gpu_map_params.size must be 0 or sizeof(nvrm_gpu_map_params)"));

	gp = (nvrm_gpu_map_params){ 0, 0x4, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_INVAL);
	CHECK(msg_is(cl, "unknown mapping flags"));

	gp = (nvrm_gpu_map_params){ 0, 0, va, 64 * KiB, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_RANGE);
	CHECK(msg_is(cl, "the offset is outside the object"));

	gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 128 * KiB };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_RANGE);
	CHECK(msg_is(cl, "the range runs past the end of the object"));

	gp = (nvrm_gpu_map_params){ 0, 0, va + 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the address, offset and length must be multiples of "
	    "the object's page size"));

	gp = (nvrm_gpu_map_params){ 0, 0, va + 128 * KiB, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_RANGE);
	CHECK(msg_is(cl, "is not inside one reservation"));

	gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m2, &gp), NVRM_E_RANGE);
	CHECK(msg_is(cl, "overlaps another mapping"));

	/* an unmap of an address that is not mapped */
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va + 4096), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the object has no mapping at"));

	nvrm_mem_free(m);
	nvrm_mem_free(m2);
	nvrm_client_close(cl);
}

/* ---- the CPU mappings ---------------------------------------------------- */

/* Every rule of a CPU mapping, with the message each refusal carries. */
static void
test_map_cpu_rules(void)
{
	nvrm_client *cl, *plain;
	nvrm_mem *m, *user;
	void *addr = NULL;
	unsigned char buf[8];
	static char pages[65536] __attribute__((aligned(65536)));

	plain = open_client(0, 0, 0);
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 4, 4);

	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 4096, &user), NVRM_OK);

	/* registered pages are already in the caller's address space */
	CHECK_EQ(nvrm_mem_map_cpu(user, NVRM_CPU_READ, &addr), NVRM_E_INVAL);
	CHECK(msg_is(cl, "registered user pages are already in the caller's "
	    "address space"));

	/* the client was not opened with the mapping right */
	{
		nvrm_mem *pm = alloc_mem(plain, NVRM_MEM_SYSMEM, 4096, 0);

		CHECK_EQ(nvrm_mem_map_cpu(pm, NVRM_CPU_READ, &addr),
		    NVRM_E_DENIED);
		CHECK(msg_is(plain, "NVRM_OPEN_ALLOW_MAP"));
		nvrm_mem_free(pm);
	}

	/* the protection is READ and/or WRITE */
	CHECK_EQ(nvrm_mem_map_cpu(m, 0, &addr), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the protection is not NVRM_CPU_READ and/or "
	    "NVRM_CPU_WRITE"));

	CHECK_EQ(nvrm_mem_map_cpu(m, 8, &addr), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the protection is not NVRM_CPU_READ and/or "
	    "NVRM_CPU_WRITE"));

	/* an object that is mapped already */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_BUSY);
	CHECK(msg_is(cl, "the object is mapped already"));

	/* the access the mapping does not allow */
	CHECK_EQ(nvrm_mem_write(m, 0, buf, 1), NVRM_E_DENIED);
	CHECK(msg_is(cl, "the mapping does not allow this access"));

	/* the access outside the object */
	CHECK_EQ(nvrm_mem_read(m, 4096, buf, 1), NVRM_E_RANGE);
	CHECK(msg_is(cl, "the access is outside the object"));

	/* an object that is not mapped */
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the object is not mapped"));
	CHECK_EQ(nvrm_mem_read(m, 0, buf, 1), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the object is not mapped"));

	nvrm_mem_free(user);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	nvrm_client_close(plain);
}

/* ---- sharing ------------------------------------------------------------- */

/* Registered pages cannot be exported, and a descriptor that is not an
 * export cannot be imported. */
static void
test_share_rules(void)
{
	nvrm_client *cl;
	nvrm_mem *user, *m;
	int fd = -1;
	static char pages[65536] __attribute__((aligned(65536)));

	cl = open_client(0, 0, 0);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 4096, &user), NVRM_OK);

	CHECK_EQ(nvrm_mem_export_fd(user, &fd), NVRM_E_INVAL);
	CHECK(msg_is(cl, "registered user pages cannot be exported"));

	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK(fd >= 0);
	/* the descriptor is closed: it is not an export any more */
	close(fd);
	{
		nvrm_mem *im = NULL;

		CHECK_EQ(nvrm_mem_import_fd(cl, fd, &im), NVRM_E_RM);
		CHECK(msg_is(cl, "not an export"));
	}

	nvrm_mem_free(user);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
}

/* ---- the refusal paths --------------------------------------------------- */

/*
 * A fork child may only release what it holds: every call that would
 * create or act on an RM object is refused, and says why.
 */
static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

static void
test_fork_child_refusals(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL, *x = NULL;
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	nvrm_va_params vp = { 0, 0, 64 * KiB, 0, 0 };
	uint64_t va = 0;
	int fd = -1;

	cl = open_client(NVRM_OPEN_ALLOW_MAP, 4, 4);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);

	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_va_reserve(cl, &vp, &va), NVRM_E_DENIED);
	CHECK(msg_is(cl, "this process did not open the client (it is a fork() child)"));
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &x), NVRM_E_DENIED);
	CHECK(msg_is(cl, "this process did not open the client (it is a fork() child)"));
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_DENIED);
	CHECK(msg_is(cl, "this process did not open the client (it is a fork() child)"));
	CHECK_EQ(nvrm_mem_import_fd(cl, fd, &x), NVRM_E_DENIED);
	CHECK(msg_is(cl, "this process did not open the client (it is a fork() child)"));
	nvrm_getpid_hook = NULL;

	/* the owner is the parent again: the calls work */
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &x), NVRM_OK);
	if (x != NULL)
		nvrm_mem_free(x);

	close(fd);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
}

/*
 * In capability mode nothing can be opened, so the pre-opened spare
 * descriptors are all there is: when they are gone the call says which
 * option raises the number.
 */
static int capmode;

static int
hook_capmode(void)
{
	return (capmode);
}

static void
test_no_spare_descriptor(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *m2;
	void *addr = NULL, *addr2 = NULL;

	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);

	capmode = 1;
	nvrm_capmode_hook = hook_capmode;
	/* the one spare descriptor serves the first mapping ... */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	/* ... and the second finds none */
	CHECK_EQ(nvrm_mem_map_cpu(m2, NVRM_CPU_READ, &addr2), NVRM_E_NOSLOT);
	CHECK(msg_is(cl, "none can be opened in capability mode (raise "
	    "nvrm_open_opts.map_slots)"));
	capmode = 0;
	nvrm_capmode_hook = NULL;

	nvrm_mem_free(m);
	nvrm_mem_free(m2);
	nvrm_client_close(cl);
}

/* ---- the channels -------------------------------------------------------- */

static nvrm_chan *
chan_new(nvrm_client *cl, uint32_t engines, uint32_t entries)
{
	nvrm_chan_params p = { .engines = engines, .entries = entries };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	return (ch);
}

/* Every rule of a channel's creation, each refusal with its own message. */
static void
test_chan_create_rules(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_client *plain = open_client(0, 0, 0);
	nvrm_chan_params p;
	nvrm_chan *ch = NULL;
	nvrm_client_stats st = { .size = sizeof(st) };
	int copy_ok;

	p = (nvrm_chan_params){ .size = 7, .engines = NVRM_ENG_COMPUTE };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(ch == NULL);
	CHECK(msg_is(cl, "nvrm_chan_params.size must be 0 or "
	    "sizeof(nvrm_chan_params)"));

	p = (nvrm_chan_params){ .engines = 0 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "engines must be a nonzero subset of NVRM_ENG_KNOWN"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_KNOWN + 1 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "engines must be a nonzero subset of NVRM_ENG_KNOWN"));

	p = (nvrm_chan_params){ .engines = UINT32_MAX };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "engines must be a nonzero subset of NVRM_ENG_KNOWN"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE, .flags = 1 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "unknown channel flags"));

	/* in range, but not a power of two */
	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE, .entries = 12 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));
	p.entries = NVRM_CHAN_ENTRIES_MAX - 1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE, .entries = 3 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE,
	    .entries = NVRM_CHAN_ENTRIES_MIN / 2 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE,
	    .entries = NVRM_CHAN_ENTRIES_MAX * 2 };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));

	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE, .entries = UINT32_MAX };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(msg_is(cl, "entries must be a power of two between 8 and 32768"));

	/* the client has no mapping right: the ring cannot be mapped */
	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE };
	CHECK_EQ(nvrm_chan_create(plain, &p, &ch), NVRM_E_DENIED);
	CHECK(msg_is(plain, "open the client with NVRM_OPEN_ALLOW_MAP to "
	    "create a channel"));

	/* a backend that cannot bind the copy class on a graphics runlist */
	copy_ok = nvrm_fake_chan_ops.copy_on_graphics;
	nvrm_fake_chan_ops.copy_on_graphics = 0;
	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE |
	    NVRM_ENG_COPY };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "the backend cannot bind the copy class on a "
	    "graphics-runlist channel"));
	nvrm_fake_chan_ops.copy_on_graphics = copy_ok;

	/* a fork child may not create a channel */
	nvrm_getpid_hook = other_pid;
	p = (nvrm_chan_params){ .engines = NVRM_ENG_COMPUTE };
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_DENIED);
	CHECK(msg_is(cl, DENIED_FORK));
	nvrm_getpid_hook = NULL;

	/* allocation failures: the context, then the slot table */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOMEM);
	CHECK(msg_is(cl, "out of memory"));
	fail_calloc_at(2);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOMEM);
	CHECK(msg_is(cl, "out of memory"));
	fail_calloc_at(0);

	/* every refusal left nothing behind */
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 0);
	CHECK_EQ(st.live_mem, 0);
	CHECK_EQ(st.live_reservations, 0);
	CHECK(ch == NULL);

	nvrm_client_close(plain);
	nvrm_client_close(cl);
}

/* A backend without channels, and one without destroy or forget. */
static void
test_chan_backend_refusals(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_backend_ops no_chan = *cl->ops;
	const nvrm_backend_ops *saved = cl->ops;
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE };
	nvrm_chan *ch = NULL;
	nvrm_chan_alloc al = { .size = sizeof(al) };
	int (*destroy)(nvrm_bchan *, char *, size_t) = nvrm_fake_chan_ops.destroy;
	void (*forget)(nvrm_bchan *) = nvrm_fake_chan_ops.forget;

	no_chan.chan = NULL;
	cl->ops = &no_chan;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "the backend has no channels"));
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "this backend does not record the parameters of a "
	    "channel allocation"));
	cl->ops = saved;

	nvrm_fake_chan_ops.destroy = NULL;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "the backend has no channel destroy or forget "
	    "operation"));
	nvrm_fake_chan_ops.destroy = destroy;
	nvrm_fake_chan_ops.forget = NULL;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "the backend has no channel destroy or forget "
	    "operation"));
	nvrm_fake_chan_ops.forget = forget;

	nvrm_client_close(cl);
}

/* The parameters of the last allocation: a null result, the size member,
 * and a backend that keeps none. */
static void
test_chan_alloc_get_rules(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_chan_alloc al;

	CHECK_EQ(nvrm_chan_alloc_get(cl, NULL), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_chan_alloc_get() wants a structure to fill"));

	memset(&al, 0, sizeof(al));
	al.size = 7;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_chan_alloc.size must be 0 or "
	    "sizeof(nvrm_chan_alloc)"));

	memset(&al, 0, sizeof(al));
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOTSUP);
	CHECK(msg_is(cl, "this backend does not record the parameters of a "
	    "channel allocation: run against the RM backend to see them"));

	nvrm_client_close(cl);
}

static nvrm_gp_entry
good_entry(void)
{
	nvrm_gp_entry e = { 0x10000, 1, 0 };

	return (e);
}

/* Every rule of a submit's arguments, each refusal with its own message. */
static void
test_chan_submit_rules(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_chan *ch = chan_new(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_gp_entry e[8];
	nvrm_submit_opts o;
	nvrm_submit_result r;
	unsigned i;

	for (i = 0; i < 8; i++)
		e[i] = good_entry();
	memset(&r, 0, sizeof(r));

	o = (nvrm_submit_opts){ 7, 0, 0 };
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &o, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_submit_opts.size must be 0 or "
	    "sizeof(nvrm_submit_opts)"));

	o = (nvrm_submit_opts){ 0, 0x2, 0 };
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &o, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "unknown submit flags"));

	r.size = 7;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_submit_result.size must be 0 or "
	    "sizeof(nvrm_submit_result)"));
	r.size = 0;

	CHECK_EQ(nvrm_chan_submit(ch, e, 0, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "a submit needs at least one element"));

	e[0].va = 0;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 0 has an invalid GPU address"));
	e[0].va = 0x10002;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 0 has an invalid GPU address"));
	e[0].va = 1ULL << 40;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 0 has an invalid GPU address"));
	e[0].va = UINT64_MAX;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 0 has an invalid GPU address"));
	e[0] = good_entry();

	e[1].dwords = 0;
	CHECK_EQ(nvrm_chan_submit(ch, e, 2, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 1 has an invalid dword count"));
	e[1].dwords = 1U << 21;
	CHECK_EQ(nvrm_chan_submit(ch, e, 2, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 1 has an invalid dword count"));
	e[1].dwords = UINT32_MAX;
	CHECK_EQ(nvrm_chan_submit(ch, e, 2, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 1 has an invalid dword count"));
	e[1] = good_entry();

	e[2].flags = 0x4;
	CHECK_EQ(nvrm_chan_submit(ch, e, 3, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 2 has unknown flags"));
	e[2] = good_entry();

	/* the last element may not be INCOMPLETE */
	e[1].flags = NVRM_GP_INCOMPLETE;
	CHECK_EQ(nvrm_chan_submit(ch, e, 2, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "element 1 is INCOMPLETE without a terminator"));
	CHECK_EQ(r.accepted, 0);
	e[1] = good_entry();

	/* an INCOMPLETE run longer than the ring allows in one batch */
	for (i = 0; i < 7; i++)
		e[i].flags = NVRM_GP_INCOMPLETE;
	e[7].flags = 0;
	CHECK_EQ(nvrm_chan_submit(ch, e, 8, NULL, &r), NVRM_E_INVAL);
	CHECK(msg_is(cl, "the INCOMPLETE run starting at element 0 needs 8 "
	    "slots; at most 6 fit in a batch"));

	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
}

/* A fork child may not submit, kick or wait, and says why. */
static void
test_chan_fork_child(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_chan *ch = chan_new(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_gp_entry e = good_entry();
	nvrm_submit_result r = { 0 };

	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_E_DENIED);
	CHECK(msg_is(cl, DENIED_FORK));
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_E_DENIED);
	CHECK(msg_is(cl, DENIED_FORK));
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 1000000), NVRM_E_DENIED);
	CHECK(msg_is(cl, DENIED_FORK));
	nvrm_getpid_hook = NULL;
	nvrm_fake_chan_manual(0);

	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
}

/* The wait: a point never submitted, a deadline that passes, a dead channel. */
static void
test_chan_wait_rules(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_chan *ch = chan_new(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_gp_entry e = good_entry();
	nvrm_submit_result r = { 0 };
	nvrm_chan_status st;
	unsigned space;

	/* a point the channel never reached */
	CHECK_EQ(nvrm_chan_wait(ch, 5, 1000000), NVRM_E_INVAL);
	CHECK(msg_is(cl, "point 5 exceeds submitted point 0"));
	CHECK_EQ(nvrm_chan_wait(ch, UINT64_MAX, 1000000), NVRM_E_INVAL);
	CHECK(msg_is(cl, "exceeds submitted point 0"));
	/* point 0 is always done */
	CHECK_EQ(nvrm_chan_wait(ch, 0, 1000000), NVRM_OK);

	/* work the GPU does not finish: the deadline passes */
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 2000000), NVRM_E_TIMEOUT);
	CHECK(msg_is(cl, "timed out waiting for progress point 1: the "
	    "semaphore 0x"));

	/* the channel dies: the wait, the submit, the kick and the space
	 * query all say the channel is lost */
	nvrm_fake_chan_fault(ch, 91);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 2000000), NVRM_E_LOST);
	CHECK(msg_is(cl, "the channel is dead (error notifier 91): destroy it "
	    "and create a new channel"));
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_E_LOST);
	CHECK(msg_is(cl, "the channel is dead (error notifier 91)"));
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_E_LOST);
	CHECK(msg_is(cl, "the channel is dead (error notifier 91)"));
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_E_LOST);
	CHECK(msg_is(cl, "the channel is dead (error notifier 91)"));

	/* the status of a dead channel is still readable */
	memset(&st, 0, sizeof(st));
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, 91);
	nvrm_fake_chan_manual(0);

	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
}

/* The size members of the channel's two getters. */
static void
test_chan_getter_sizes(void)
{
	nvrm_client *cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_chan *ch = chan_new(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_chan_status st;
	nvrm_chan_info in;

	memset(&st, 0, sizeof(st));
	st.size = 7;
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_chan_status.size must be 0 or "
	    "sizeof(nvrm_chan_status)"));
	memset(&in, 0, sizeof(in));
	in.size = 7;
	CHECK_EQ(nvrm_chan_info_get(ch, &in), NVRM_E_INVAL);
	CHECK(msg_is(cl, "nvrm_chan_info.size must be 0 or "
	    "sizeof(nvrm_chan_info)"));

	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
}


/* ---- the names ----------------------------------------------------------- */

/*
 * Every error and every reason has an identifier, a text and a way back
 * from the identifier to the number.  A number that is not one of them is
 * refused, not guessed.
 */
static void
test_names(void)
{
	int e, r;
	int j;

	for (e = 0; e < NVRM_E__COUNT; e++) {
		const char *id = nvrm_error_id(e);
		const char *text = nvrm_strerror(e);

		CHECK(id != NULL && *id != '\0');
		CHECK(text != NULL && *text != '\0');
		CHECK(strcmp(id, "unknown") != 0);
		CHECK(strcmp(text, "unknown error") != 0);
		for (j = 0; j < e; j++)		/* no two errors share an id */
			CHECK(strcmp(nvrm_error_id(j), id) != 0);
	}
	CHECK_STR(nvrm_strerror(-1), "unknown error");
	CHECK_STR(nvrm_error_id(-1), "unknown");
	CHECK_STR(nvrm_strerror(NVRM_E__COUNT), "unknown error");
	CHECK_STR(nvrm_error_id(NVRM_E__COUNT), "unknown");

	for (r = 1; r < NVRM_R__COUNT; r++) {
		const char *id = nvrm_reason_id(r);
		const char *text = nvrm_reason_text(r);

		CHECK(id != NULL && *id != '\0');
		CHECK(text != NULL && *text != '\0');
		CHECK(strcmp(id, "unknown") != 0);
		CHECK(strcmp(text, "unknown reason") != 0);
		CHECK_EQ(nvrm_reason_from_id(id), r);
		for (j = 1; j < r; j++)		/* no two reasons share an id */
			CHECK(strcmp(nvrm_reason_id(j), id) != 0);
	}
	CHECK_STR(nvrm_reason_id(-1), "unknown");
	CHECK_STR(nvrm_reason_text(-1), "unknown reason");
	CHECK_STR(nvrm_reason_id(NVRM_R__COUNT), "unknown");
	CHECK_EQ(nvrm_reason_from_id(NULL), -1);
	CHECK_EQ(nvrm_reason_from_id("no_such_reason"), -1);
}

/* ---- the table ----------------------------------------------------------- */

#define NEG_TESTS(X)						\
	X("core", test_core_enumerate_options) \
	X("core", test_core_refresh_io) \
	X("client", test_client_open_rules) \
	X("client", test_client_getter_sizes) \
	X("reserve", test_va_reserve_rules) \
	X("reserve", test_va_release_rules) \
	X("alloc", test_mem_alloc_rules) \
	X("alloc", test_mem_register_user_rules) \
	X("alloc", test_mem_info_size) \
	X("map", test_map_gpu_rules) \
	X("cpu", test_map_cpu_rules) \
	X("share", test_share_rules) \
	X("closed", test_fork_child_refusals) \
	X("closed", test_no_spare_descriptor) \
	X("chan", test_chan_create_rules) \
	X("chan", test_chan_backend_refusals) \
	X("chan", test_chan_alloc_get_rules) \
	X("chan", test_chan_submit_rules) \
	X("chan", test_chan_fork_child) \
	X("chan", test_chan_wait_rules) \
	X("chan", test_chan_getter_sizes) \
	X("names", test_names)

/* Every test runs on a fresh fake GPU context. */
#define NEG_WRAP(group, fn)					\
static void							\
w_##fn(void)							\
{								\
	setup("discrete");					\
	fn();							\
	teardown();						\
}
#define NEG_ROW(group, fn)	{ group, w_##fn, 0 },
NEG_TESTS(NEG_WRAP)

static const struct t_entry tests[] = { NEG_TESTS(NEG_ROW) };

int
main(void)
{
	setenv("NVRM_BACKEND", "fake", 1);
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("neg_test"));
}
