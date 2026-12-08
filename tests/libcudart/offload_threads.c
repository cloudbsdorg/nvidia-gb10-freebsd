/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_threads.c - four threads registering and unregistering at once
 */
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
