/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_sha256.c - the SHA-256 digest of the members of the container,
 * written from FIPS 180-4.  The container carries its own digest so the
 * runtime and the static archive need no library but libc: a program that
 * links libcudart_static.a names no -lmd.
 */
#include <stdint.h>
#include <string.h>

#include "cnfatbin.h"

/* The sizes FIPS 180-4 gives: a block of 64 bytes, a digest of 32. */
#define SHA256_BLOCK_BYTES 64
#define SHA256_DIGEST_BYTES 32
#define SHA256_ROUNDS 64
#define SHA256_LENGTH_BYTES 8
/* The last block of a message holds the 0x80 mark, zeros and the length. */
#define SHA256_PAD_MARK 0x80

static const uint32_t round_constant[SHA256_ROUNDS] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
	0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
	0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
	0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
	0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
	0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
	0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
	0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static uint32_t
rotate_right(uint32_t value, unsigned bits)
{
	return (value >> bits) | (value << (32 - bits));
}

/* One block into the state.  Time: O(1).  Space: O(1). */
static void
sha256_block(uint32_t state[8], const uint8_t block[SHA256_BLOCK_BYTES])
{
	uint32_t w[SHA256_ROUNDS];
	uint32_t v[8];
	unsigned i;

	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)block[i * 4] << 24 |
		    (uint32_t)block[i * 4 + 1] << 16 |
		    (uint32_t)block[i * 4 + 2] << 8 | block[i * 4 + 3];
	for (i = 16; i < SHA256_ROUNDS; i++) {
		uint32_t s0 = rotate_right(w[i - 15], 7) ^
		    rotate_right(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = rotate_right(w[i - 2], 17) ^
		    rotate_right(w[i - 2], 19) ^ (w[i - 2] >> 10);

		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	memcpy(v, state, sizeof(v));
	for (i = 0; i < SHA256_ROUNDS; i++) {
		uint32_t s1 = rotate_right(v[4], 6) ^ rotate_right(v[4], 11) ^
		    rotate_right(v[4], 25);
		uint32_t choose = (v[4] & v[5]) ^ (~v[4] & v[6]);
		uint32_t t1 = v[7] + s1 + choose + round_constant[i] + w[i];
		uint32_t s0 = rotate_right(v[0], 2) ^ rotate_right(v[0], 13) ^
		    rotate_right(v[0], 22);
		uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^
		    (v[1] & v[2]);
		uint32_t t2 = s0 + majority;

		v[7] = v[6];
		v[6] = v[5];
		v[5] = v[4];
		v[4] = v[3] + t1;
		v[3] = v[2];
		v[2] = v[1];
		v[1] = v[0];
		v[0] = t1 + t2;
	}
	for (i = 0; i < 8; i++)
		state[i] += v[i];
}

/* The digest of size bytes.  Time: O(size).  Space: O(1). */
static void
sha256_digest(const uint8_t *data, size_t size,
    uint8_t digest[SHA256_DIGEST_BYTES])
{
	uint32_t state[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
	};
	uint8_t tail[SHA256_BLOCK_BYTES * 2];
	uint64_t bits = (uint64_t)size * 8;
	size_t whole = size - size % SHA256_BLOCK_BYTES;
	size_t rest = size - whole;
	size_t tail_size;
	size_t i;

	for (i = 0; i < whole; i += SHA256_BLOCK_BYTES)
		sha256_block(state, data + i);
	memset(tail, 0, sizeof(tail));
	if (rest > 0)
		memcpy(tail, data + whole, rest);
	tail[rest] = SHA256_PAD_MARK;
	/* The mark and the length need one more block when the rest leaves
	 * fewer than nine bytes. */
	tail_size = rest + 1 + SHA256_LENGTH_BYTES <= SHA256_BLOCK_BYTES ?
	    SHA256_BLOCK_BYTES : SHA256_BLOCK_BYTES * 2;
	for (i = 0; i < SHA256_LENGTH_BYTES; i++)
		tail[tail_size - 1 - i] = (uint8_t)(bits >> (8 * i));
	for (i = 0; i < tail_size; i += SHA256_BLOCK_BYTES)
		sha256_block(state, tail + i);
	for (i = 0; i < 8; i++) {
		digest[i * 4] = (uint8_t)(state[i] >> 24);
		digest[i * 4 + 1] = (uint8_t)(state[i] >> 16);
		digest[i * 4 + 2] = (uint8_t)(state[i] >> 8);
		digest[i * 4 + 3] = (uint8_t)state[i];
	}
}

int
cnfatbin_sha256_hex(const uint8_t *data, size_t size, char *out)
{
	static const char digits[] = "0123456789abcdef";
	uint8_t digest[SHA256_DIGEST_BYTES];
	size_t i;

	sha256_digest(data, size, digest);
	/* Time: O(digest length).  Space: O(1). */
	for (i = 0; i < SHA256_DIGEST_BYTES; i++) {
		out[i * 2] = digits[(digest[i] >> 4) & 0x0f];
		out[i * 2 + 1] = digits[digest[i] & 0x0f];
	}
	out[SHA256_DIGEST_BYTES * 2] = '\0';
	return 0;
}
