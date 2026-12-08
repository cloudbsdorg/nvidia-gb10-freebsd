/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_parse_refused.c - the images the parser refuses and the parse mode
 */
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
