/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_fuzz.c - the fuzzed images through the scan and the registration
 */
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
