/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_wire.h - the byte-level helpers the reader and the writer of the
 * container share: little-endian fields, range checks and alignment.  The
 * header is internal to the cuda-native fatbin sources; no tool includes it.
 */
#ifndef CNFATBIN_WIRE_H
#define CNFATBIN_WIRE_H

#include <stdint.h>

/* The number of strings every entry carries: triple, arch and our two. */
#define CNFATBIN_STRINGS_PER_ENTRY 4

static inline uint16_t
read_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t
read_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
read_le64(const uint8_t *p)
{
	return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static inline void
write_le16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value & 0xff);
	p[1] = (uint8_t)((value >> 8) & 0xff);
}

static inline void
write_le32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t)(value & 0xff);
	p[1] = (uint8_t)((value >> 8) & 0xff);
	p[2] = (uint8_t)((value >> 16) & 0xff);
	p[3] = (uint8_t)((value >> 24) & 0xff);
}

static inline void
write_le64(uint8_t *p, uint64_t value)
{
	write_le32(p, (uint32_t)(value & 0xffffffffu));
	write_le32(p + 4, (uint32_t)((value >> 32) & 0xffffffffu));
}

/*
 * Is the half-open range [offset, offset + length) inside [0, total)?
 * The subtraction never overflows, so the answer is always correct.
 */
static inline int
in_range(uint64_t offset, uint64_t length, uint64_t total)
{
	if (offset > total)
		return 0;
	if (length > total - offset)
		return 0;
	return 1;
}

static inline uint64_t
align_up(uint64_t value, uint64_t alignment)
{
	uint64_t rest = value % alignment;

	if (rest == 0)
		return value;
	return value + (alignment - rest);
}

#endif /* CNFATBIN_WIRE_H */
