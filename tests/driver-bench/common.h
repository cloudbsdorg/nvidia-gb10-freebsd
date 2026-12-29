// SPDX-License-Identifier: BSD-2-Clause
#include <err.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
	pci_address_size = sizeof("ffffffff:ff:ff.7"),
	affine_scale = 2,
	affine_bias = 2,
	affine_step = 1,
	elements = 1 << 20,
	threads = 256,
	max_batch = 256,
	warmups = 3,
	rounds = 101,
	test_rounds = 3,
	max_copy = 256 << 20,
	min_copy = 4096
};
static const uint64_t second = 1000000000;
static float data[elements];
static int fixture;
static unsigned loops;
static int fault(const char *name)
{
	if (!fixture)
		return 0;
	const char *s = getenv("FAULT");
	return s && !strcmp(s, name);
}
static uint64_t now(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t))
		err(1, "clock");
	return t.tv_sec * second + t.tv_nsec;
}
static void image(const void *buf, size_t bytes)
{
	FILE *out = fopen("image", "wb");
	if (!out || !bytes || fwrite(buf, 1, bytes, out) != bytes ||
	    fclose(out))
		err(1, "image");
}
static void fill(void)
{
	for (unsigned i = 0; i < elements; i++)
		data[i] = i;
}
static void verify(unsigned n)
{
	for (unsigned i = 0; i < elements; i++)
		if (data[i] != (float)(affine_scale * i + affine_bias + affine_step * n))
			errx(1, "wrong byte at element %u", i);
}
typedef uint64_t (*operation)(unsigned);
static void measure(const char *name, unsigned arg, operation once)
{
	unsigned count = fixture ? test_rounds : rounds;
	for (int i = 0; i < warmups; i++)
		once(arg);
	printf("%s %u", name, arg);
	if (!fault("empty"))
		for (unsigned i = 0; i < count; i++)
			printf(" %ju", (uintmax_t)once(arg));
	puts("");
}
static void submissions(operation once)
{
	const unsigned batches[] = {1, 16, max_batch};
	for (unsigned i = 0; i < sizeof(batches) / sizeof(*batches); i++)
		measure("submit", batches[i], once);
}
static void compute(operation once)
{
	measure("affine", 1, once);
	measure("loop", loops, once);
}
