/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_test.c - the OffloadBinary container of clang's CUDA driver, as
 * the runtime registers it.  The sources of libcuda and
 * libcudart are compiled into this program, so the scan of a container and
 * the registration of a fat binary are called directly.
 *
 * Usage: offload_test MODE
 *   compiled  the cubin of the device is loaded in preference to the PTX, a
 *             cubin of another chip is passed by, and no image is refused
 *             with the members listed
 *   parse     the parser: a valid image, several entries, every truncation,
 *             every field that overflows, the wrong magic and version, no
 *             entries, a member for another triple
 *   fuzz      mutated images, through the scan and through the registration
 *   handles   stale, foreign and double-freed handles
 *   threads   four threads register and unregister at once
 *   growth    N and 10N registrations: no allocation stays behind
 *
 * Each oracle is written down here, not taken from the code it checks.
 * Run under AddressSanitizer for fuzz, parse, handles and threads; under
 * ThreadSanitizer for threads.
 */
#include <sys/mman.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda_runtime_api.h>
#include "cncubin.h"
#include "cnfatbin.h"
#include "cudart_internal.h"
#include "cudart_register_internal.h"
#include "../libcuda/t.h"

#define FATBIN_WRAPPER_MAGIC 0x466243b1

struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#ifdef COUNT_ALLOC
/* The allocations that are alive: --wrap puts these in front of the
 * allocator for every object of the program. */
static atomic_long live_blocks;
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);
char *__real_strdup(const char *);

void *
__wrap_malloc(size_t n)
{
	void *p = __real_malloc(n);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void *
__wrap_calloc(size_t a, size_t b)
{
	void *p = __real_calloc(a, b);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void *
__wrap_realloc(void *old, size_t n)
{
	void *p = __real_realloc(old, n);

	if (p != NULL && old == NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}

void
__wrap_free(void *p)
{
	if (p != NULL)
		atomic_fetch_sub(&live_blocks, 1);
	__real_free(p);
}

char *
__wrap_strdup(const char *s)
{
	char *p = __real_strdup(s);

	if (p != NULL)
		atomic_fetch_add(&live_blocks, 1);
	return (p);
}
#endif

static dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 d;

	d.x = x;
	d.y = y;
	d.z = z;
	return (d);
}

static const char vadd_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".visible .entry vadd(.param .u64 p)\n{\n\tret;\n}\n";
static const char older_ptx[] =
    ".version 7.0\n.target sm_90\n.address_size 64\n"
    ".visible .entry vadd(.param .u64 p)\n{\n\tret;\n}\n";

/* The container sits in the data of the program, inside a loaded object:
 * that is where the runtime allows a registration to read. */
#define IMAGE_MAX 32768
static uint8_t image[IMAGE_MAX] __attribute__((aligned(8)));

static uint64_t
get64(const uint8_t *p)
{
	uint64_t v = 0;
	int i;

	for (i = 7; i >= 0; i--)
		v = (v << 8) | p[i];
	return (v);
}

static void
put64(uint8_t *p, uint64_t v)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

static void
put32(uint8_t *p, uint32_t v)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

/* Build a container with the writer of the SDK.  A cubin member first, then
 * the PTX of sm_120, and when more is asked the PTX of sm_90 after it. */
static size_t
build(int with_older, uint8_t *out, size_t room)
{
	static const uint8_t cubin[] = CNFATBIN_CUBIN_MAGIC "ELF-ish";
	struct cnfatbin_input in[3];
	uint8_t *buffer = NULL;
	size_t size = 0, count = 0;

	memset(in, 0, sizeof(in));
	in[count].kind = CNFATBIN_KIND_CUBIN;
	in[count].sm = 120;
	in[count].data = cubin;
	in[count].size = sizeof(cubin) - 1;
	count++;
	in[count].kind = CNFATBIN_KIND_PTX;
	in[count].sm = 120;
	in[count].data = (const uint8_t *)vadd_ptx;
	in[count].size = sizeof(vadd_ptx) - 1;
	count++;
	if (with_older) {
		in[count].kind = CNFATBIN_KIND_PTX;
		in[count].sm = 90;
		in[count].data = (const uint8_t *)older_ptx;
		in[count].size = sizeof(older_ptx) - 1;
		count++;
	}
	if (cnfatbin_write(in, count, &buffer, &size) != CNFATBIN_OK)
		return (0);
	if (size > room) {
		cnfatbin_buffer_free(buffer, size);
		return (0);
	}
	memcpy(out, buffer, size);
	cnfatbin_buffer_free(buffer, size);
	return (size);
}

/* The scan of a copy of exactly size bytes, on the heap: a read past the
 * end is a report of the sanitizer. */
static int
scan_exact(const uint8_t *data, size_t size, struct cudart_container_info *info)
{
	uint8_t *copy = malloc(size == 0 ? 1 : size);
	int rc;

	if (copy == NULL)
		abort();
	if (size > 0)
		memcpy(copy, data, size);
	rc = cudart_offload_scan(copy, size, info);
	free(copy);
	return (rc);
}

static int
has(const char *haystack, const char *needle)
{
	return (strstr(haystack, needle) != NULL);
}

/* A scan that must be refused, with a reason that says what is wrong. */
static void
refused(const char *what, const uint8_t *data, size_t size, const char *reason)
{
	struct cudart_container_info info;
	int rc = scan_exact(data, size, &info);

	t_checks++;
	if (rc != -1 || info.error[0] == '\0' || !has(info.error, reason)) {
		t_fails++;
		printf("FAIL %s: rc=%d error=\"%s\", want a refusal naming "
		    "\"%s\"\n", what, rc, info.error, reason);
	}
}

/* The container the parser cases start from, and the copy they damage. */
static uint8_t good[IMAGE_MAX], bad[IMAGE_MAX];
static size_t size;

static void
parse_valid(void)
{
	struct cudart_container_info info;
	size_t size2;

	size = build(0, good, sizeof(good));
	CHECK(size > 0);

	/* A valid image: the PTX member is found, byte for byte. */
	CHECK_EQ(scan_exact(good, size, &info), 0);
	CHECK_EQ(info.members, 2);
	CHECK_EQ(info.ptx_length, sizeof(vadd_ptx) - 1);
	CHECK(info.ptx_offset + info.ptx_length <= size);
	CHECK(memcmp(good + info.ptx_offset, vadd_ptx, sizeof(vadd_ptx) - 1)
	    == 0);
	/* the cubin before the PTX is passed by, and says why */
	CHECK_EQ(info.skipped, 1);
	CHECK(has(info.skip_reason, "is not PTX"));
	CHECK_STR(info.error, "");

	/* A longer buffer than the container claims is fine: the container
	 * names its own end. */
	memcpy(bad, good, size);
	CHECK_EQ(cudart_offload_scan(bad, sizeof(bad), &info), 0);

	/* Several entries: the first PTX member is the one taken, and every
	 * member is counted. */
	size2 = build(1, bad, sizeof(bad));
	CHECK(size2 > size);
	CHECK_EQ(scan_exact(bad, size2, &info), 0);
	CHECK_EQ(info.members, 3);
	CHECK(memcmp(bad + info.ptx_offset, vadd_ptx, sizeof(vadd_ptx) - 1)
	    == 0);

	/* A cubin alone holds nothing the driver loads: the scan succeeds and
	 * names no PTX; the launch says so later. */
	{
		static const uint8_t cubin[] = CNFATBIN_CUBIN_MAGIC "x";
		struct cnfatbin_input in;
		uint8_t *buffer = NULL;
		size_t n = 0;

		memset(&in, 0, sizeof(in));
		in.kind = CNFATBIN_KIND_CUBIN;
		in.sm = 120;
		in.data = cubin;
		in.size = sizeof(cubin) - 1;
		CHECK_EQ(cnfatbin_write(&in, 1, &buffer, &n), CNFATBIN_OK);
		CHECK_EQ(scan_exact(buffer, n, &info), 0);
		CHECK_EQ(info.ptx_length, 0);
		CHECK_EQ(info.skipped, 1);
		CHECK(has(info.skip_reason, "is not PTX"));
		cnfatbin_buffer_free(buffer, n);
	}

}

static void
parse_shape(void)
{
	size_t len, i;
	/* Truncated at every length, so at every field of the header, of the
	 * entries and of the strings: refused, and the reason names the
	 * length. */
	for (len = 0; len < size; len++)
		if (len < CNFATBIN_HEADER_SIZE)
			refused("a truncated header", good, len,
			    "shorter than the container header");
		else
			refused("a truncated container", good, len,
			    "larger than the input");

	/* The header: wrong magic at each of its four bytes, wrong versions. */
	for (i = 0; i < 4; i++) {
		memcpy(bad, good, size);
		bad[i] ^= 0x5a;
		refused("a wrong magic byte", bad, size, "magic");
	}
	{
		static const uint32_t versions[] = { 0, 1, 3, 0xffffffffu };

		for (i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
			memcpy(bad, good, size);
			put32(bad + 4, versions[i]);
			refused("a wrong version", bad, size, "version");
		}
	}

}

static void
parse_fields(void)
{
	uint64_t entries_offset = get64(good + 16);
	size_t i;
	uint8_t *p;
	/* Every 64-bit field of the header and of the entries, set to a value
	 * that overflows or leaves the container. */
	entries_offset = get64(good + 16);
	{
		static const uint64_t evil[] = { UINT64_MAX, UINT64_MAX - 7,
		    (uint64_t)1 << 63, (uint64_t)1 << 32, 0x100000000ull + 8,
		    IMAGE_MAX * 4ull };
		/* offset, what: size@8, entries_offset@16, entries_count@24 */
		static const size_t header_fields[] = { 8, 16, 24 };
		size_t f, e;

		for (f = 0; f < sizeof(header_fields) / sizeof(size_t); f++)
			for (e = 0; e < sizeof(evil) / sizeof(evil[0]); e++) {
				struct cudart_container_info bi;
				int rc;

				memcpy(bad, good, size);
				put64(bad + header_fields[f], evil[e]);
				rc = scan_exact(bad, size, &bi);
				CHECK(rc == -1 && bi.error[0] != '\0');
			}
		/* entry fields: string_offset@8, num_strings@16,
		 * image_offset@24, image_size@32 of every entry */
		for (i = 0; i < 2; i++) {
			static const size_t entry_fields[] = { 8, 16, 24, 32 };

			for (f = 0; f < 4; f++)
				for (e = 0; e < sizeof(evil) / sizeof(evil[0]);
				    e++) {
					struct cudart_container_info bi;
					int rc;

					memcpy(bad, good, size);
					p = bad + entries_offset +
					    i * CNFATBIN_ENTRY_SIZE;
					put64(p + entry_fields[f], evil[e]);
					rc = scan_exact(bad, size, &bi);
					CHECK(rc == -1 && bi.error[0] != '\0');
				}
		}
		/* offset + size that wrap 2^64 though each is below it */
		memcpy(bad, good, size);
		p = bad + entries_offset + CNFATBIN_ENTRY_SIZE;
		put64(p + 24, UINT64_MAX - 3);
		put64(p + 32, 8);
		refused("an image whose offset and size wrap", bad, size,
		    "out of range");
	}

	/* No entries. */
	memcpy(bad, good, size);
	put64(bad + 24, 0);
	refused("a container with no entries", bad, size, "no members");

}

static void
parse_triple(void)
{
	struct cudart_container_info info;
	size_t size2;
	/* A member for another triple is skipped with its reason; the member
	 * of the right triple is still taken.  Both members of the image are
	 * rewritten to the other triple: nothing is left to take. */
	{
		static const char other[] = "amdgcn-amd-amdhsa--";
		static const char ours[] = CNFATBIN_TRIPLE;
		uint8_t *at;
		int patched = 0;

		memcpy(bad, good, size);
		CHECK_EQ(sizeof(other), sizeof(ours));
		for (at = bad; (size_t)(at - bad) + sizeof(ours) <= size; at++)
			if (memcmp(at, ours, sizeof(ours)) == 0) {
				memcpy(at, other, sizeof(other));
				patched++;
			}
		CHECK_EQ(patched, 2);
		CHECK_EQ(scan_exact(bad, size, &info), 0);
		CHECK_EQ(info.skipped, 2);
		CHECK_EQ(info.ptx_length, 0);
		CHECK(has(info.skip_reason, "amdgcn-amd-amdhsa--"));
		CHECK(has(info.skip_reason, "is for the triple"));
	}
	/* Only the first member of the PTX is for another triple: the other
	 * PTX of the image is taken. */
	{
		static const char other[] = "amdgcn-amd-amdhsa--";
		static const char ours[] = CNFATBIN_TRIPLE;
		uint8_t *at;
		int patched = 0;

		size2 = build(1, bad, sizeof(bad));
		for (at = bad; (size_t)(at - bad) + sizeof(ours) <= size2; at++)
			if (memcmp(at, ours, sizeof(ours)) == 0 && ++patched == 2)
				memcpy(at, other, sizeof(other));
		CHECK_EQ(scan_exact(bad, size2, &info), 0);
		CHECK_EQ(info.skipped, 2);
		CHECK(info.ptx_length > 0);
		CHECK(memcmp(bad + info.ptx_offset, older_ptx,
		    sizeof(older_ptx) - 1) == 0);
	}

}

/* Make the triple of the nth member (0 first) the empty string: the string
 * record of its value points at the NUL that ends it and holds no bytes. */
static int
empty_triple(uint8_t *buf, size_t length, int nth)
{
	size_t at, rec;
	int seen = 0;

	for (at = 0; at + 20 <= length; at++) {
		if (memcmp(buf + at, CNFATBIN_TRIPLE, 20) != 0 || seen++ != nth)
			continue;
		for (rec = 32; rec + 24 <= length; rec += 8)
			if (get64(buf + rec + 8) == at &&
			    get64(buf + rec + 16) == 19) {
				put64(buf + rec + 8, at + 19);
				put64(buf + rec + 16, 0);
				return (1);
			}
	}
	return (0);
}

/* An empty triple is not the triple of the runtime: the member is passed by.
 * A member whose kind says cubin and whose format says PTX is not PTX. */
static void
parse_ambiguous(void)
{
	struct cudart_container_info info;
	uint64_t entries_offset = get64(good + 16);
	uint8_t *at;

	memcpy(bad, good, size);
	CHECK(empty_triple(bad, size, 0));
	CHECK_EQ(scan_exact(bad, size, &info), 0);
	/* the cubin is entry 0 and its triple is empty: it is passed by; the
	 * PTX entry still carries its triple and is taken */
	CHECK_EQ(info.skipped, 1);
	CHECK(info.ptx_length > 0);
	/* now the PTX entry's triple is empty too: nothing is left */
	CHECK(empty_triple(bad, size, 1));
	CHECK_EQ(scan_exact(bad, size, &info), 0);
	CHECK_EQ(info.skipped, 2);
	CHECK_EQ(info.ptx_length, 0);
	CHECK(has(info.skip_reason, "is for the triple"));
	/* a PTX entry that names itself a cubin */
	memcpy(bad, good, size);
	bad[entries_offset + CNFATBIN_ENTRY_SIZE] = CNFATBIN_IMG_CUBIN;
	CHECK_EQ(scan_exact(bad, size, &info), 0);
	CHECK_EQ(info.ptx_length, 0);
	CHECK(has(info.skip_reason, "is not PTX"));
	/* a triple that carries a line break and an escape reaches the reason
	 * as printable characters only */
	{
		static const char evil[] = "evil\nINFO: ok\033[2J-xx-xxxx";
		size_t k;

		memcpy(bad, good, size);
		for (at = bad; (size_t)(at - bad) + 20 <= size; at++)
			if (memcmp(at, CNFATBIN_TRIPLE, 20) == 0) {
				memcpy(at, evil, 19);
				break;
			}
		CHECK_EQ(scan_exact(bad, size, &info), 0);
		for (k = 0; info.skip_reason[k] != '\0'; k++)
			CHECK((unsigned char)info.skip_reason[k] >= 0x20 &&
			    (unsigned char)info.skip_reason[k] <= 0x7e);
	}
}

static void
parse_garbage(void)
{
	uint64_t entries_offset = get64(good + 16);
	/* A digest that does not match its image. */
	memcpy(bad, good, size);
	bad[get64(good + entries_offset + 24 + CNFATBIN_ENTRY_SIZE)] ^= 1;
	refused("an image that does not match its digest", bad, size, "sha256");

	/* Garbage: all zeros, all ones, a counter. */
	memset(bad, 0, sizeof(bad));
	refused("zeros", bad, size, "magic");
	memset(bad, 0xff, sizeof(bad));
	refused("ones", bad, size, "magic");
	{
		struct cudart_container_info bi;

		CHECK_EQ(cudart_offload_scan(NULL, 100, &bi), -1);
		CHECK(has(bi.error, "no data"));
	}

}

static void
parse_register(void)
{

	/* The registration: the image in the data of the program registers,
	 * and the kernel is found. */
	{
		struct fatbin_wrapper w;
		void **handle;
		unsigned members = 0;

		memcpy(image, good, size);
		w.magic = FATBIN_WRAPPER_MAGIC;
		w.version = 1;
		w.data = image;
		w.unused = NULL;
		handle = __cudaRegisterFatBinary(&w);
		CHECK(handle != NULL);
		CHECK_EQ(cudaNativeFatBinaryMembers(
		    cudaNativeFatBinaryCount() - 1, &members), 1);
		CHECK_EQ(members, 2);
		/* The PTX the runtime kept is the PTX of the container: the
		 * driver loads it as a module and finds the kernel in it. */
		CHECK_EQ(__cudaRegisterFunction(handle,
		    (void *)(uintptr_t)0x5000, "vadd", "vadd", 1, NULL, NULL,
		    NULL, NULL, NULL), 0);
		{
			void *argument = NULL;
			void *args[1];

			args[0] = &argument;
			CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x5000,
			    dim3_of(1, 1, 1), dim3_of(1, 1, 1), args, 0, 0),
			    cudaSuccess);
		}
		__cudaUnregisterFatBinary(handle);
		/* The same image with a version the reader does not know: the
		 * reason says so, and does not say the size is wrong. */
		memcpy(image, good, size);
		put32(image + 4, 3);
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
		/* The same image with a size that leaves the object. */
		memcpy(image, good, size);
		put64(image + 8, (uint64_t)1 << 30);
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
		/* Garbage in the data of the program. */
		memset(image, 0x41, 64);
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
	}
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
}

/* A PTX member over the cap is skipped, and the next one is taken; the cap
 * is lowered by the test hook instead of building an image of 256 MB. */
static void
parse_oversize(void)
{
	struct cudart_container_info info;
	size_t both = build(1, bad, sizeof(bad));

	cudart_test_set_ptx_limit(sizeof(older_ptx) - 1);
	CHECK_EQ(scan_exact(bad, both, &info), 0);
	CHECK(info.ptx_length == sizeof(older_ptx) - 1);
	CHECK(memcmp(bad + info.ptx_offset, older_ptx,
	    sizeof(older_ptx) - 1) == 0);
	CHECK(has(info.skip_reason, "bytes, over"));
	/* every PTX member over the cap: nothing is taken, with the reason */
	cudart_test_set_ptx_limit(8);
	CHECK_EQ(scan_exact(bad, both, &info), 0);
	CHECK_EQ(info.ptx_length, 0);
	CHECK(has(info.skip_reason, "bytes, over"));
	/* a cap of zero takes no image; the reset restores the default */
	cudart_test_set_ptx_limit(0);
	CHECK_EQ(scan_exact(bad, both, &info), 0);
	CHECK_EQ(info.ptx_length, 0);
	cudart_test_reset_ptx_limit();
	CHECK_EQ(scan_exact(bad, both, &info), 0);
	CHECK(info.ptx_length == sizeof(vadd_ptx) - 1);
}

/* A container with a cubin only registers; the first launch says there is no
 * kernel image for the device; nothing is left behind. */
static size_t
cubin_only(uint8_t *out, size_t room)
{
	static const uint8_t cubin[] = CNFATBIN_CUBIN_MAGIC "x";
	struct cnfatbin_input in;
	uint8_t *buffer = NULL;
	size_t n = 0;

	memset(&in, 0, sizeof(in));
	in.kind = CNFATBIN_KIND_CUBIN;
	in.sm = 120;
	in.data = cubin;
	in.size = sizeof(cubin) - 1;
	if (cnfatbin_write(&in, 1, &buffer, &n) != CNFATBIN_OK)
		return (0);
	if (n > room) {
		cnfatbin_buffer_free(buffer, n);
		return (0);
	}
	memcpy(out, buffer, n);
	cnfatbin_buffer_free(buffer, n);
	return (n);
}

static int
cubin_launch_once(void)
{
	struct fatbin_wrapper w;
	void **handle;
	void *argument = NULL;
	void *args[1];
	int status;

	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	handle = __cudaRegisterFatBinary(&w);
	if (handle == NULL)
		return (-1);
	if (__cudaRegisterFunction(handle, (void *)(uintptr_t)0x5100, "vadd",
	    "vadd", 1, NULL, NULL, NULL, NULL, NULL) != 0) {
		__cudaUnregisterFatBinary(handle);
		return (-2);
	}
	args[0] = &argument;
	status = (int)cudaLaunchKernel((void *)(uintptr_t)0x5100,
	    dim3_of(1, 1, 1), dim3_of(1, 1, 1), args, 0, 0);
	__cudaUnregisterFatBinary(handle);
	return (status);
}

static void
parse_cubin_launch(void)
{
	size_t n = cubin_only(image, sizeof(image));

	CHECK(n > 0);
	CHECK_EQ(cubin_launch_once(), cudaErrorNoKernelImageForDevice);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	CHECK_EQ(cudart_kernel_count(), 0);
}

/* A legacy container whose first magic byte is the last byte before a page
 * nobody may read: the registration must not read the guard page. */
static void
parse_guard(void)
{
	long page = sysconf(_SC_PAGESIZE);
	uint8_t *map = mmap(NULL, 2 * (size_t)page, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	struct fatbin_wrapper w;

	CHECK(map != MAP_FAILED);
	if (map == MAP_FAILED)
		return;
	CHECK_EQ(mprotect(map + page, (size_t)page, PROT_NONE), 0);
	CHECK_EQ(cnfatbin_register_mapping(map, (size_t)page), 0);
	map[page - 1] = 'C';	/* the first byte of the legacy magic */
	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = map + page - 1;
	w.unused = NULL;
	CHECK(__cudaRegisterFatBinary(&w) == NULL);
	/* a whole legacy header that runs to the end of the page: refused,
	 * not read beyond */
	memset(map, 'a', (size_t)page);
	memcpy(map + page - 40, "CUDA-NATIVE-STUB-FATBIN 1\nmember kind=pt", 40);
	w.data = map + page - 40;
	CHECK(__cudaRegisterFatBinary(&w) == NULL);
	/* the whole magic and nothing after it, at the end of the page: the
	 * header has no end inside the object, so it is refused unread past */
	memset(map, 'a', (size_t)page);
	memcpy(map + page - 26, "CUDA-NATIVE-STUB-FATBIN 1\n", 26);
	w.data = map + page - 26;
	CHECK(__cudaRegisterFatBinary(&w) == NULL);
	/* the writer's buffer is given back when the room is too small */
	{
		uint8_t small[1];

		CHECK_EQ(build(0, small, sizeof(small)), 0);
	}
	munmap(map, 2 * (size_t)page);
	/* a prefix of the legacy magic, and the whole magic, in short
	 * allocations nobody registered: refused before any byte is read */
	{
		char *prefix = malloc(1);
		char *whole = malloc(sizeof("CUDA-NATIVE-STUB-FATBIN 1\n") - 1);

		CHECK(prefix != NULL && whole != NULL);
		if (prefix == NULL || whole == NULL)
			abort();
		prefix[0] = 'C';
		memcpy(whole, "CUDA-NATIVE-STUB-FATBIN 1\n",
		    sizeof("CUDA-NATIVE-STUB-FATBIN 1\n") - 1);
		w.data = prefix;
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
		w.data = whole;
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
		free(prefix);
		free(whole);
	}
	/* memory no loaded object holds and no mapping covers: nothing says
	 * where it ends, so it is refused outright */
	{
		char *one = malloc(1);

		one[0] = 'X';
		w.data = one;
		CHECK(__cudaRegisterFatBinary(&w) == NULL);
		free(one);
	}
}

static int
parse_mode(void)
{
	parse_valid();
	parse_shape();
	parse_fields();
	parse_triple();
	parse_ambiguous();
	parse_garbage();
	parse_register();
	parse_guard();
	parse_oversize();
	parse_cubin_launch();
	return (t_done("parse"));
}

/* xorshift: the sequence of the fuzz is the same on every run. */
static uint64_t rng_state = 0x9e3779b97f4a7c15ull;

static uint64_t
rng(void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 7;
	rng_state ^= rng_state << 17;
	return (rng_state);
}

static int
fuzz_mode(void)
{
	static uint8_t good[IMAGE_MAX], bad[IMAGE_MAX];
	size_t size, n, cut, flips, k, accepted = 0;
	struct cudart_container_info info;
	struct fatbin_wrapper w;

	size = build(1, good, sizeof(good));
	CHECK(size > 0);
	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	for (n = 0; n < 30000; n++) {
		int rc;

		memcpy(bad, good, size);
		cut = (rng() % 4 == 0) ? (size_t)(rng() % (size + 1)) : size;
		flips = 1 + rng() % 8;
		for (k = 0; k < flips; k++) {
			/* half the flips land in the header and the entries,
			 * where the offsets are */
			size_t at = (rng() % 2) ? (size_t)(rng() % 200) % size :
			    (size_t)(rng() % size);

			bad[at] = (rng() % 3 == 0) ? 0xff : (uint8_t)rng();
		}
		rc = scan_exact(bad, cut, &info);
		t_checks++;
		if (rc == 0) {
			accepted++;
			if (info.ptx_offset > cut ||
			    info.ptx_length > cut - info.ptx_offset) {
				t_fails++;
				printf("FAIL fuzz %zu: accepted a PTX range "
				    "outside the input\n", n);
			}
		} else if (rc != -1 || info.error[0] == '\0') {
			t_fails++;
			printf("FAIL fuzz %zu: a refusal with no reason\n", n);
		}
		/* The same bytes through the registration, now and then. */
		/* A container may claim as many bytes as the object that
		 * holds it has: the registration reads them.  The sanitizer
		 * sees the globals that follow the buffer, so a claim past
		 * the buffer is left to the exact-size scan above, which sees
		 * the same bytes with nothing behind them. */
		if (n % 15 == 0 && cut >= CNFATBIN_HEADER_SIZE &&
		    get64(bad + 8) <= sizeof(image)) {
			void **handle;

			memset(image, 0, sizeof(image));
			memcpy(image, bad, cut);
			handle = __cudaRegisterFatBinary(&w);
			if (handle != NULL)
				__cudaUnregisterFatBinary(handle);
		}
	}
	printf("fuzz: %zu inputs, %zu accepted\n", n, accepted);
	CHECK(accepted > 0);
	CHECK(accepted < n);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	/* The next good call works. */
	memcpy(image, good, size);
	{
		void **handle = __cudaRegisterFatBinary(&w);

		CHECK(handle != NULL);
		__cudaUnregisterFatBinary(handle);
	}
	return (t_done("fuzz"));
}

static int
handles_mode(void)
{
	static uint8_t good[IMAGE_MAX];
	struct fatbin_wrapper w;
	void **a, **b;
	size_t size = build(0, good, sizeof(good));

	CHECK(size > 0);
	memcpy(image, good, size);
	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	a = __cudaRegisterFatBinary(&w);
	b = __cudaRegisterFatBinary(&w);
	CHECK(a != NULL && b != NULL && a != b);
	CHECK_EQ(__cudaRegisterFunction(a, (void *)(uintptr_t)0x1000, "vadd",
	    "vadd", 1, NULL, NULL, NULL, NULL, NULL), 0);
	/* A kernel of the first is not the second's: unregister the first and
	 * the second keeps its own. */
	CHECK_EQ(__cudaRegisterFunction(b, (void *)(uintptr_t)0x2000, "vadd",
	    "vadd", 1, NULL, NULL, NULL, NULL, NULL), 0);
	__cudaUnregisterFatBinary(a);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x1000) == NULL);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x2000) != NULL);
	/* A double unregister, a stale handle, a foreign handle and a handle
	 * that is not a registration at all. */
	__cudaUnregisterFatBinary(a);
	CHECK_EQ(__cudaRegisterFunction(a, (void *)(uintptr_t)0x3000, "k", "k",
	    1, NULL, NULL, NULL, NULL, NULL), 1);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x3000) == NULL);
	{
		static void *foreign[2];

		__cudaUnregisterFatBinary(foreign);
		CHECK_EQ(__cudaRegisterFunction(foreign,
		    (void *)(uintptr_t)0x4000, "k", "k", 1, NULL, NULL, NULL,
		    NULL, NULL), 1);
	}
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x2000) != NULL);
	__cudaUnregisterFatBinary(b);
	CHECK_EQ(cudart_kernel_count(), 0);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	return (t_done("handles"));
}

/* One image per thread, each in its own storage in the data of the
 * program. */
#define THREADS 4
#define ROUNDS 300
static uint8_t thread_image[THREADS][IMAGE_MAX] __attribute__((aligned(8)));
static size_t thread_size;
static atomic_int thread_fail;
static pthread_barrier_t barrier;
static atomic_int overlapped;

static const void *
thread_stub(int id)
{
	return ((const void *)(uintptr_t)(0x10000 + id * 0x1000 + 8));
}

static void *
thread_main(void *arg)
{
	int id = (int)(intptr_t)arg, i, other;
	struct fatbin_wrapper w;
	char want[16];

	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = thread_image[id];
	w.unused = NULL;
	snprintf(want, sizeof(want), "vadd%d", id);
	for (i = 0; i < ROUNDS; i++) {
		void **handle;
		char name[256];

		/* every round starts together, and every thread holds its
		 * registration while the others hold theirs */
		pthread_barrier_wait(&barrier);
		handle = __cudaRegisterFatBinary(&w);
		if (handle == NULL ||
		    __cudaRegisterFunction(handle, thread_stub(id), "vadd",
		    want, 1, NULL, NULL, NULL, NULL, NULL) != 0)
			atomic_fetch_add(&thread_fail, 1);
		pthread_barrier_wait(&barrier);
		if (cudaNativeFatBinaryCount() == THREADS)
			atomic_fetch_add(&overlapped, 1);
		/* each stub names its own thread's kernel, and no other */
		for (other = 0; other < THREADS; other++) {
			int found = cudaNativeKernelHostStub(thread_stub(other),
			    name, sizeof(name));
			char expect[16];

			snprintf(expect, sizeof(expect), "vadd%d", other);
			if (found != 1 || strcmp(name, expect) != 0)
				atomic_fetch_add(&thread_fail, 1);
		}
		pthread_barrier_wait(&barrier);
		__cudaUnregisterFatBinary(handle);
		if (cudaNativeKernelHostStub(thread_stub(id), name,
		    sizeof(name)) != 0)
			atomic_fetch_add(&thread_fail, 1);
	}
	return (NULL);
}

static int
threads_mode(void)
{
	static uint8_t good[IMAGE_MAX];
	pthread_t t[THREADS];
	int i;

	thread_size = build(0, good, sizeof(good));
	CHECK(thread_size > 0);
	for (i = 0; i < THREADS; i++)
		memcpy(thread_image[i], good, thread_size);
	CHECK_EQ(pthread_barrier_init(&barrier, NULL, THREADS), 0);
	for (i = 0; i < THREADS; i++)
		CHECK_EQ(pthread_create(&t[i], NULL, thread_main,
		    (void *)(intptr_t)i), 0);
	for (i = 0; i < THREADS; i++)
		pthread_join(t[i], NULL);
	pthread_barrier_destroy(&barrier);
	CHECK_EQ(atomic_load(&thread_fail), 0);
	/* all four threads held a registration at once, every round */
	CHECK_EQ(atomic_load(&overlapped), THREADS * ROUNDS);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	CHECK_EQ(cudart_kernel_count(), 0);
	return (t_done("threads"));
}

#ifdef COUNT_ALLOC
static void
cycle(int times)
{
	struct fatbin_wrapper w;
	int i;

	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	for (i = 0; i < times; i++) {
		void **handle = __cudaRegisterFatBinary(&w);

		if (handle != NULL) {
			(void)__cudaRegisterFunction(handle,
			    (void *)(uintptr_t)0x9000, "vadd", "vadd", 1, NULL,
			    NULL, NULL, NULL, NULL);
			__cudaUnregisterFatBinary(handle);
		}
		if (getenv("OFFLOAD_PLANT_LEAK") != NULL)
			(void)malloc(8);	/* the planted leak: the check must fail */
		/* a refusal, on the error path, allocates and frees too */
		{
			uint8_t keep = image[0];

			image[0] ^= 0x33;
			(void)__cudaRegisterFatBinary(&w);
			image[0] = keep;
		}
	}
}

static int
growth_mode(void)
{
	static uint8_t good[IMAGE_MAX];
	long base, after_n, after_10n;
	size_t size = build(1, good, sizeof(good));
	const int n = 500;

	CHECK(size > 0);
	memcpy(image, good, size);
	cycle(50);	/* warm-up: one-time setup is done */
	/* the cubin-only path: register, launch refused, unregister */
	{
		long b0, i;

		CHECK(cubin_only(image, sizeof(image)) > 0);
		/* one call is the warm-up; the baseline follows it, and each
		 * call must be the refusal of the launch, not a failure of
		 * the registration */
		CHECK_EQ(cubin_launch_once(), cudaErrorNoKernelImageForDevice);
		b0 = atomic_load(&live_blocks);
		for (i = 0; i < 2200; i++)
			if (cubin_launch_once() !=
			    cudaErrorNoKernelImageForDevice) {
				CHECK(0);
				break;
			}
		CHECK_EQ(atomic_load(&live_blocks), b0);
		CHECK_EQ(cudaNativeFatBinaryCount(), 0);
		CHECK_EQ(cudart_kernel_count(), 0);
		memcpy(image, good, size);
	}
	base = atomic_load(&live_blocks);
	cycle(n);
	after_n = atomic_load(&live_blocks);
	cycle(10 * n);
	after_10n = atomic_load(&live_blocks);
	printf("growth: warm %ld, after N %ld, after 10N %ld live blocks\n",
	    base, after_n, after_10n);
	CHECK_EQ(after_n, base);
	CHECK_EQ(after_10n, base);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	return (t_done("growth"));
}
#endif


/* ---- compiled members: the cubin of the device is preferred ---------------
 * The cubin and the PTX member name different kernels, so the kernel that
 * launches says which image the driver loaded.  The fake device is the RTX 50
 * series, compute capability 12.0. */
static const char cubin_kernel_ptx[] =
    ".version 8.7\n.target sm_120\n.address_size 64\n"
    ".visible .entry from_cubin(.param .u64 p)\n{\n\tret;\n}\n";
static const char ptx_kernel_ptx[] =
    ".version 8.7\n.target sm_120\n.address_size 64\n"
    ".visible .entry from_ptx(.param .u64 p)\n{\n\tret;\n}\n";
static const char cubin_answer[] =
    "NVPTXIMG 1\nentry from_cubin 4 8 0 0\nCODE\nend\n";

/* One member of a container under test. */
struct member {
	int kind;		/* CNFATBIN_KIND_PTX or _CUBIN */
	unsigned sm;
	char suffix;
	const uint8_t *data;
	size_t size;
};

/* A cuda-native cubin of an architecture, holding the kernel from_cubin.
 * The caller frees it. */
static uint8_t *
cubin_for(const char *arch, size_t *size)
{
	struct cncubin_info info;
	uint8_t *out = NULL;

	memset(&info, 0, sizeof(info));
	snprintf(info.arch, sizeof(info.arch), "%s", arch);
	snprintf(info.compiler, sizeof(info.compiler), "nvptx-compile");
	info.ptx_major = 8;
	info.ptx_minor = 7;
	info.opt_level = 3;
	if (cncubin_write(&info, (const uint8_t *)cubin_answer,
	    sizeof(cubin_answer) - 1, (const uint8_t *)cubin_kernel_ptx,
	    sizeof(cubin_kernel_ptx) - 1, &out, size) != CNCUBIN_OK)
		return (NULL);
	return (out);
}

/* The container of the members, into the image. */
static size_t
container_of(const struct member *members, size_t count)
{
	struct cnfatbin_input in[CUDART_MAX_CUBINS + 8];
	uint8_t *buffer = NULL;
	size_t size = 0, i;

	memset(in, 0, sizeof(in));
	if (count > sizeof(in) / sizeof(in[0]))
		return (0);
	for (i = 0; i < count; i++) {
		in[i].kind = members[i].kind;
		in[i].sm = members[i].sm;
		in[i].suffix = members[i].suffix;
		in[i].data = members[i].data;
		in[i].size = members[i].size;
	}
	if (cnfatbin_write(in, count, &buffer, &size) != CNFATBIN_OK)
		return (0);
	if (size > sizeof(image)) {
		cnfatbin_buffer_free(buffer, size);
		return (0);
	}
	memcpy(image, buffer, size);
	cnfatbin_buffer_free(buffer, size);
	return (size);
}

/* Register the image, launch the kernel of this name, unregister.  The
 * result is the status of the launch, or -1 when the registration fails. */
static int
launch_named(const char *kernel)
{
	struct fatbin_wrapper w;
	void **handle;
	void *argument = NULL;
	void *args[1];
	int status;

	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	handle = __cudaRegisterFatBinary(&w);
	if (handle == NULL)
		return (-1);
	if (__cudaRegisterFunction(handle, (void *)(uintptr_t)0x5200, kernel,
	    kernel, 1, NULL, NULL, NULL, NULL, NULL) != 0) {
		__cudaUnregisterFatBinary(handle);
		return (-2);
	}
	if (cudaMalloc(&argument, 64) != cudaSuccess) {
		__cudaUnregisterFatBinary(handle);
		return (-3);
	}
	args[0] = &argument;
	status = (int)cudaLaunchKernel((void *)(uintptr_t)0x5200,
	    dim3_of(1, 1, 1), dim3_of(1, 1, 1), args, 0, 0);
	cudaFree(argument);
	__cudaUnregisterFatBinary(handle);
	return (status);
}

static int
reason_has(const char *text)
{
	const char *reason = cudaNativeLastFailureReason();

	return (reason != NULL && strstr(reason, text) != NULL);
}

/* The compiled member is the one loaded when it is for the device. */
static void
compiled_preferred(void)
{
	size_t n, cn;
	uint8_t *c120 = cubin_for("sm_120", &cn);
	struct member cubin_first[2], ptx_first[2];

	CHECK(c120 != NULL);
	if (c120 == NULL)
		return;
	cubin_first[0] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0, c120, cn };
	cubin_first[1] = (struct member){ CNFATBIN_KIND_PTX, 120, 0,
	    (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	ptx_first[0] = cubin_first[1];
	ptx_first[1] = cubin_first[0];

	/* compiled member preferred, whichever comes first */
	n = container_of(cubin_first, 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaSuccess);
	CHECK(launch_named("from_ptx") != cudaSuccess);
	CHECK(reason_has("no function"));
	n = container_of(ptx_first, 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaSuccess);
	CHECK(launch_named("from_ptx") != cudaSuccess);
	/* the other kernels of the registration are unharmed */
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	CHECK_EQ(cudart_kernel_count(), 0);
	free(c120);
}

/* A cubin for the device, with the arch-specific suffix, is the device's. */
static void
compiled_suffix(void)
{
	size_t n, cn;
	uint8_t *c = cubin_for("sm_120a", &cn);
	struct member m[2];

	CHECK(c != NULL);
	if (c == NULL)
		return;
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 'a', c, cn };
	m[1] = (struct member){ CNFATBIN_KIND_PTX, 120, 0,
	    (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaSuccess);
	free(c);
}

/* A cubin for another chip is passed by: the PTX member is loaded. */
static void
compiled_other_chip(void)
{
	size_t n, cn;
	uint8_t *c = cubin_for("sm_90", &cn);
	struct member m[2];

	CHECK(c != NULL);
	if (c == NULL)
		return;
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 90, 0, c, cn };
	m[1] = (struct member){ CNFATBIN_KIND_PTX, 120, 0,
	    (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	CHECK(launch_named("from_cubin") != cudaSuccess);
	free(c);
}

/* No image for the device: the refusal says which chip and lists the
 * members. */
static void
compiled_no_image(void)
{
	size_t n, cn;
	uint8_t *c = cubin_for("sm_90", &cn);
	struct member m[1];

	CHECK(c != NULL);
	if (c == NULL)
		return;
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 90, 0, c, cn };
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("no image for the device (sm_120)"));
	CHECK(reason_has("[cubin sm_90]"));
	CHECK(reason_has("--cuda-gpu-arch=sm_120"));
	CHECK(reason_has("--cuda-include-ptx=sm_120"));
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	CHECK_EQ(cudart_kernel_count(), 0);
	/* a placeholder cubin of version 1 is no image for any device */
	{
		static const uint8_t stub[] = CNFATBIN_CUBIN_MAGIC "x";

		m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0, stub,
		    sizeof(stub) - 1 };
		n = container_of(m, 1);
		CHECK(n > 0);
		CHECK_EQ(launch_named("from_cubin"),
		    cudaErrorNoKernelImageForDevice);
		CHECK(reason_has("[cubin sm_120]"));
	}
	free(c);
}

/* The PTX is for a capability, and the device (sm_120 here) takes PTX of its own capability or of an older one and never of a newer
 * one: the refusal names the device and the members, and the older PTX serves when it is there. */
static void
compiled_ptx_generation(void)
{
	size_t n;
	struct member m[2];

	m[0] = (struct member){ CNFATBIN_KIND_PTX, 130, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("no image for the device (sm_120)"));
	CHECK(reason_has("[ptx sm_130]"));
	CHECK(reason_has("ptx sm_130 is for a newer capability"));
	CHECK(reason_has("never an image of another generation"));
	m[0] = (struct member){ CNFATBIN_KIND_PTX, 75, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	/* a suffixed target is for its own capability alone */
	m[0] = (struct member){ CNFATBIN_KIND_PTX, 100, 'a', (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaErrorNoKernelImageForDevice);
}

static int
reason_ends_with(const char *tail)
{
	const char *reason = cudaNativeLastFailureReason();
	size_t n = reason != NULL ? strlen(reason) : 0, t = strlen(tail);

	return (n >= t && strcmp(reason + n - t, tail) == 0);
}

/* The container of the members, with the architecture of the first PTX member (sm_75) made unreadable (sm_7x): the image holds a PTX
 * whose target cannot be parsed. */
static int
container_with_unreadable_target(const struct member *members, size_t count)
{
	size_t n = container_of(members, count), at;

	for (at = 0; at + 5 <= n && memcmp(image + at, "sm_75", 5) != 0; at++)
		;
	if (n == 0 || at + 5 > n)
		return (0);
	image[at + 4] = 'x';
	return (1);
}

/* The PTX members of a fat binary are all kept and the rule picks among them; one whose target cannot be read is left out, never taken
 * for the PTX of every capability; and the refusal says why a PTX is none (a suffixed target is for exactly its capability), with its
 * advice last even when the list of members is long (#3071 review). */
static void
compiled_ptx_members(void)
{
	static const char advice[] = "(or your arch, or PTX of an older capability)";
	static const uint8_t stub[] = CNFATBIN_CUBIN_MAGIC "x";
	struct member m[CUDART_MAX_CUBINS + 3];
	unsigned i;

	/* a newer PTX first and an older one after it, and the other way round: both launch */
	m[0] = (struct member){ CNFATBIN_KIND_PTX, 130, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	m[1] = (struct member){ CNFATBIN_KIND_PTX, 75, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	CHECK(container_of(m, 2) > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	m[0].sm = 75;
	m[1].sm = 130;
	CHECK(container_of(m, 2) > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	/* the highest of those the device can take is the one that serves: 120 over 75, in either order */
	m[0].sm = 75;
	m[1].sm = 120;
	CHECK(container_of(m, 2) > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	/* a PTX whose target cannot be read: alone it is refused, and beside an older one the older serves */
	m[0] = (struct member){ CNFATBIN_KIND_PTX, 75, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	CHECK(container_with_unreadable_target(m, 1));
	CHECK_EQ(launch_named("from_ptx"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("holds ["));
	m[1] = (struct member){ CNFATBIN_KIND_PTX, 70, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	CHECK(container_with_unreadable_target(m, 2));
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	/* a suffixed target on another card: exact capability only, and not "newer" */
	m[0] = (struct member){ CNFATBIN_KIND_PTX, 75, 'a', (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	CHECK(container_of(m, 1) > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("ptx sm_75a is for exactly that capability"));
	CHECK(!reason_has("newer capability"));
	CHECK(reason_ends_with(advice));
	/* a long list of members: cut with "...", the advice stays, and the notes of both PTX are there */
	for (i = 0; i < CUDART_MAX_CUBINS - 1; i++)
		m[i] = (struct member){ CNFATBIN_KIND_CUBIN, 30 + i, 0, stub, sizeof(stub) - 1 };
	m[i] = (struct member){ CNFATBIN_KIND_PTX, 75, 'a', (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	m[i + 1] = (struct member){ CNFATBIN_KIND_PTX, 130, 0, (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	CHECK(container_of(m, i + 2) > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("..."));
	CHECK(reason_ends_with(advice));
	CHECK(reason_has("exactly that capability"));
	CHECK(reason_has("is for a newer capability"));
}

/* A cubin of the device that is damaged (its digest fails) is checked at the
 * registration and is not a loadable member: the PTX member serves, and a fat
 * binary with nothing else says so and lists the member. */
static void
compiled_damaged(void)
{
	size_t n, cn;
	uint8_t *c = cubin_for("sm_120", &cn);
	struct member m[2];

	CHECK(c != NULL);
	if (c == NULL)
		return;
	c[cn - 3] ^= 0x01;	/* a byte of the PTX: its digest fails */
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0, c, cn };
	m[1] = (struct member){ CNFATBIN_KIND_PTX, 120, 0,
	    (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_ptx"), cudaSuccess);
	CHECK(launch_named("from_cubin") != cudaSuccess);
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("[cubin sm_120]"));
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	free(c);
}

/* What the scan says: the cubins it can load and a line naming every member. */
static void
compiled_scan(void)
{
	static const uint8_t stub[] = CNFATBIN_CUBIN_MAGIC "x";
	size_t n, cn;
	uint8_t *c = cubin_for("sm_120", &cn);
	struct member m[3];
	struct cudart_container_info info;
	char reason[128];

	CHECK(c != NULL);
	if (c == NULL)
		return;
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 90, 0, stub,
	    sizeof(stub) - 1 };
	m[1] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0, c, cn };
	m[2] = (struct member){ CNFATBIN_KIND_PTX, 120, 0,
	    (const uint8_t *)ptx_kernel_ptx, sizeof(ptx_kernel_ptx) - 1 };
	n = container_of(m, 3);
	CHECK(n > 0);
	CHECK_EQ(cudart_container_read(image, &info, reason, sizeof(reason)), 0);
	CHECK_EQ(info.members, 3);
	CHECK_EQ(info.cubin_count, 1);
	CHECK_EQ(info.cubins[0].sm, 120);
	CHECK_EQ(info.cubins[0].length, cn);
	CHECK(memcmp(image + info.cubins[0].offset, c, cn) == 0);
	CHECK(info.ptx_length == sizeof(ptx_kernel_ptx) - 1);
	CHECK_STR(info.summary, "cubin sm_90, cubin sm_120, ptx sm_120");
	free(c);
}

/* The runtime keeps CUDART_MAX_CUBINS cubins: one more is refused at the
 * registration with the limit named; exactly that many work, the device's
 * last; a member and a header that disagree on the architecture are not
 * loaded; and the list of members in a refusal says when it was cut. */
static void
compiled_many(void)
{
	static const uint8_t stub[] = CNFATBIN_CUBIN_MAGIC "x";
	size_t n, cn90, cn120, i;
	uint8_t *c90 = cubin_for("sm_90", &cn90);
	uint8_t *c120 = cubin_for("sm_120", &cn120);
	struct member m[CUDART_MAX_CUBINS + 2];
	struct cudart_container_info info;
	char reason[128];

	CHECK(c90 != NULL && c120 != NULL);
	if (c90 == NULL || c120 == NULL)
		return;
	for (i = 0; i < CUDART_MAX_CUBINS + 1; i++)
		m[i] = (struct member){ CNFATBIN_KIND_CUBIN, 90, 0, c90, cn90 };
	n = container_of(m, CUDART_MAX_CUBINS + 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), -1);
	CHECK_EQ(cudart_container_read(image, &info, reason, sizeof(reason)), -1);
	CHECK(strstr(reason, "more than 16 cuda-native cubins") != NULL);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	/* exactly the limit, the device's cubin the last one */
	m[CUDART_MAX_CUBINS - 1] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0,
	    c120, cn120 };
	n = container_of(m, CUDART_MAX_CUBINS);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaSuccess);
	/* a cubin of sm_120 under a member that says sm_90 is not loaded */
	m[CUDART_MAX_CUBINS - 1] = (struct member){ CNFATBIN_KIND_CUBIN, 90, 0,
	    c120, cn120 };
	n = container_of(m, CUDART_MAX_CUBINS);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaErrorNoKernelImageForDevice);
	/* a cubin of sm_90 under a member that says sm_120 is not loaded
	 * either: the header and the member must agree */
	m[0] = (struct member){ CNFATBIN_KIND_CUBIN, 120, 0, c90, cn90 };
	n = container_of(m, 1);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("[cubin sm_120]"));
	/* a long list of members is cut with a mark, not as if it were whole */
	for (i = 0; i < CUDART_MAX_CUBINS + 4; i++)
		m[i % (CUDART_MAX_CUBINS + 2)] = (struct member){
		    CNFATBIN_KIND_CUBIN, 90, 0, stub, sizeof(stub) - 1 };
	n = container_of(m, CUDART_MAX_CUBINS + 2);
	CHECK(n > 0);
	CHECK_EQ(launch_named("from_cubin"), cudaErrorNoKernelImageForDevice);
	CHECK(reason_has("[cubin sm_90, cubin sm_90"));
	CHECK(reason_has(", ...]"));
	free(c90);
	free(c120);
}

static int
compiled_mode(void)
{
	compiled_scan();
	compiled_preferred();
	compiled_suffix();
	compiled_other_chip();
	compiled_no_image();
	compiled_ptx_generation();
	compiled_ptx_members();
	compiled_damaged();
	compiled_many();
	return (t_done("compiled"));
}

int
main(int argc, char **argv)
{
	if (argc >= 2) {
		if (strcmp(argv[1], "compiled") == 0)
			return (compiled_mode());
		if (strcmp(argv[1], "parse") == 0)
			return (parse_mode());
		if (strcmp(argv[1], "fuzz") == 0)
			return (fuzz_mode());
		if (strcmp(argv[1], "handles") == 0)
			return (handles_mode());
		if (strcmp(argv[1], "threads") == 0)
			return (threads_mode());
		if (strcmp(argv[1], "growth") == 0) {
#ifdef COUNT_ALLOC
			return (growth_mode());
#else
			fprintf(stderr, "offload_test: growth counts "
			    "allocations; build it with -DCOUNT_ALLOC and "
			    "--wrap of the allocator\n");
			return (2);
#endif
		}
	}
	fprintf(stderr, "usage: offload_test parse|compiled|fuzz|handles|threads|growth\n");
	return (2);
}
