/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_parse_valid.c - the valid images and every way a header can be wrong
 */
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
