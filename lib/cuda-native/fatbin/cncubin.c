/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cncubin.c - the reader of the cuda-native cubin, version 2 (the writer is
 * cncubin_write.c) and the framing of the answer inside it.  The header is text, so the reader parses a fixed table of keys in order
 * and nothing else; the parts are found by the sizes the header gives.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"

/* Time: O(1).  Space: O(1). */
const char *
cncubin_strerror(enum cncubin_error err)
{
	static const char *const text[CNCUBIN_ERROR_COUNT] = {
		[CNCUBIN_OK] = "no error",
		[CNCUBIN_E_SHORT] = "the cubin is shorter than its header",
		[CNCUBIN_E_MAGIC] = "the bytes are not a cuda-native cubin, "
		    "version 2",
		[CNCUBIN_E_HEADER] = "the cubin header has a line that is "
		    "missing, malformed or out of order",
		[CNCUBIN_E_ARCH] = "the cubin architecture is not sm_<N> with "
		    "an optional a or f",
		[CNCUBIN_E_PTX_VERSION] = "the cubin PTX version is not "
		    "<major>.<minor>",
		[CNCUBIN_E_SIZES] = "the sizes in the cubin header do not match "
		    "the bytes of the file",
		[CNCUBIN_E_LIMIT] = "a part of the cubin is larger than the "
		    "format allows",
		[CNCUBIN_E_PTX_SHA] = "the PTX of the cubin does not match its "
		    "digest",
		[CNCUBIN_E_CODE_SHA] = "the code of the cubin does not match "
		    "its digest",
		[CNCUBIN_E_ANSWER] = "the compiler answer inside the cubin is "
		    "malformed",
		[CNCUBIN_E_NOMEM] = "out of memory",
	};

	if ((unsigned)err >= CNCUBIN_ERROR_COUNT)
		return "unknown cubin error";
	return text[err];
}

/* Time: O(1).  Space: O(1). */
int
cncubin_has_magic(const uint8_t *data, size_t size)
{
	return size >= sizeof(CNCUBIN_MAGIC_LINE) - 1 &&
	    memcmp(data, CNCUBIN_MAGIC_LINE, sizeof(CNCUBIN_MAGIC_LINE) - 1) == 0;
}

/* Time: O(length of the architecture).  Space: O(1). */
int
cncubin_parse_arch(const char *arch, unsigned *sm, char *suffix)
{
	unsigned long value = 0;
	size_t i, digits = 0;

	if (strncmp(arch, CNCUBIN_ARCH_PREFIX, sizeof(CNCUBIN_ARCH_PREFIX) - 1) != 0)
		return -1;
	for (i = sizeof(CNCUBIN_ARCH_PREFIX) - 1; arch[i] >= '0' && arch[i] <= '9'; i++) {
		value = value * 10 + (unsigned long)(arch[i] - '0');
		digits++;
		if (digits > CNCUBIN_SM_DIGITS_MAX)
			return -1;
	}
	if (digits == 0)
		return -1;
	*suffix = 0;
	if (arch[i] == 'a' || arch[i] == 'f')
		*suffix = arch[i++];
	if (arch[i] != '\0')
		return -1;
	*sm = (unsigned)value;
	return 0;
}

/* Is every character of the text a hex digit, and are there 64? */
static int
hex64(const char *text)
{
	size_t i;

	for (i = 0; i < CNFATBIN_SHA256_HEX_MAX; i++)
		if (!((text[i] >= '0' && text[i] <= '9') ||
		    (text[i] >= 'a' && text[i] <= 'f')))
			return 0;
	return text[i] == '\0';
}

/* The text of an unsigned number of at most CNCUBIN_NUMBER_DIGITS_MAX digits. */
static int
parse_u32(const char *text, unsigned long *value)
{
	size_t i;

	if (text[0] == '\0' || strlen(text) > CNCUBIN_NUMBER_DIGITS_MAX)
		return -1;
	*value = 0;
	for (i = 0; text[i] != '\0'; i++) {
		if (text[i] < '0' || text[i] > '9')
			return -1;
		*value = *value * 10 + (unsigned long)(text[i] - '0');
	}
	return 0;
}

/*
 * Take the next header line, which must be "key=value\n" for the key given;
 * the value is copied into out.  pos moves past the line.
 * Time: O(line length).  Space: O(1).
 */
static int
header_line(const uint8_t *data, size_t size, size_t *pos, const char *key,
    char *out, size_t out_size)
{
	size_t start = *pos, end, klen = strlen(key), vlen;

	/* The header is printable text: a NUL or any other control byte ends
	 * the search, so a short image is never read past its end. */
	for (end = start; end < size && end - start < CNCUBIN_LINE_MAX; end++)
		if (data[end] == '\n' || cncubin_is_control(data[end]))
			break;
	if (end >= size || data[end] != '\n')
		return -1;
	if (end - start < klen + 1 || memcmp(data + start, key, klen) != 0 ||
	    data[start + klen] != '=')
		return -1;
	vlen = end - start - klen - 1;
	if (vlen >= out_size)
		return -1;
	memcpy(out, data + start + klen + 1, vlen);
	out[vlen] = '\0';
	*pos = end + 1;
	return 0;
}

/* The PTX version "M.N". */
static int
parse_ptx_version(const char *text, struct cncubin_info *info)
{
	const char *dot = strchr(text, '.');
	char major[16];
	unsigned long a, b;

	if (dot == NULL || dot == text || dot - text >= (long)sizeof(major))
		return -1;
	memcpy(major, text, (size_t)(dot - text));
	major[dot - text] = '\0';
	if (parse_u32(major, &a) != 0 || parse_u32(dot + 1, &b) != 0 ||
	    a > CNCUBIN_PTX_VERSION_PART_MAX ||
	    b > CNCUBIN_PTX_VERSION_PART_MAX)
		return -1;
	info->ptx_major = (unsigned)a;
	info->ptx_minor = (unsigned)b;
	return 0;
}

/* The header lines after the architecture and the PTX version. */
static enum cncubin_error
header_rest(const uint8_t *data, size_t size, size_t *pos,
    struct cncubin_info *info, unsigned long *ptx_bytes,
    unsigned long *code_bytes)
{
	char value[CNCUBIN_LINE_MAX];
	unsigned long n;

	if (header_line(data, size, pos, CNCUBIN_KEY_PTX_SHA256,
	    info->ptx_sha256, sizeof(info->ptx_sha256)) != 0 ||
	    !hex64(info->ptx_sha256) ||
	    header_line(data, size, pos, CNCUBIN_KEY_CODE_SHA256,
	    info->code_sha256, sizeof(info->code_sha256)) != 0 ||
	    !hex64(info->code_sha256) ||
	    header_line(data, size, pos, CNCUBIN_KEY_COMPILER, info->compiler,
	    sizeof(info->compiler)) != 0 || info->compiler[0] == '\0')
		return CNCUBIN_E_HEADER;
	if (header_line(data, size, pos, CNCUBIN_KEY_OPT_LEVEL, value,
	    sizeof(value)) != 0 || parse_u32(value, &n) != 0 ||
	    n > CNCUBIN_OPT_LEVEL_MAX)
		return CNCUBIN_E_HEADER;
	info->opt_level = (unsigned)n;
	if (header_line(data, size, pos, CNCUBIN_KEY_DEBUG, value,
	    sizeof(value)) != 0 || parse_u32(value, &n) != 0 || n > 1)
		return CNCUBIN_E_HEADER;
	info->debug = (int)n;
	if (header_line(data, size, pos, CNCUBIN_KEY_LINEINFO, value,
	    sizeof(value)) != 0 || parse_u32(value, &n) != 0 || n > 1)
		return CNCUBIN_E_HEADER;
	info->lineinfo = (int)n;
	if (header_line(data, size, pos, CNCUBIN_KEY_PTX_BYTES, value,
	    sizeof(value)) != 0 || parse_u32(value, ptx_bytes) != 0 ||
	    header_line(data, size, pos, CNCUBIN_KEY_CODE_BYTES, value,
	    sizeof(value)) != 0 || parse_u32(value, code_bytes) != 0)
		return CNCUBIN_E_HEADER;
	return CNCUBIN_OK;
}

/* Does the part, hashed, have the digest the header gives? */
static int
digest_matches(const uint8_t *part, size_t bytes, const char *want)
{
	char hex[CNFATBIN_SHA256_HEX_MAX + 1];

	if (cnfatbin_sha256_hex(part, bytes, hex) != 0)
		return 0;
	return strcmp(hex, want) == 0;
}

/* The header, from the magic line to the separator and the limits on the
 * two sizes it names; pos is the first byte after the separator. */
static enum cncubin_error
read_header(const uint8_t *data, size_t size, struct cncubin_info *info,
    size_t *pos_out, unsigned long *ptx_bytes, unsigned long *code_bytes)
{
	char value[CNCUBIN_LINE_MAX];
	size_t pos = sizeof(CNCUBIN_MAGIC_LINE) - 1;
	enum cncubin_error err;

	memset(info, 0, sizeof(*info));
	if (size < sizeof(CNCUBIN_MAGIC_LINE) - 1)
		return CNCUBIN_E_SHORT;
	if (!cncubin_has_magic(data, size))
		return CNCUBIN_E_MAGIC;
	if (header_line(data, size, &pos, CNCUBIN_KEY_ARCH, info->arch,
	    sizeof(info->arch)) != 0)
		return CNCUBIN_E_HEADER;
	if (cncubin_parse_arch(info->arch, &info->sm, &info->suffix) != 0)
		return CNCUBIN_E_ARCH;
	if (header_line(data, size, &pos, CNCUBIN_KEY_PTX_VERSION, value,
	    sizeof(value)) != 0)
		return CNCUBIN_E_HEADER;
	if (parse_ptx_version(value, info) != 0)
		return CNCUBIN_E_PTX_VERSION;
	err = header_rest(data, size, &pos, info, ptx_bytes, code_bytes);
	if (err != CNCUBIN_OK)
		return err;
	if (size - pos < sizeof(CNCUBIN_SEPARATOR_LINE) - 1 ||
	    memcmp(data + pos, CNCUBIN_SEPARATOR_LINE,
	    sizeof(CNCUBIN_SEPARATOR_LINE) - 1) != 0 || pos > CNCUBIN_HEADER_MAX)
		return CNCUBIN_E_HEADER;
	*pos_out = pos + sizeof(CNCUBIN_SEPARATOR_LINE) - 1;
	if (*code_bytes > CNCUBIN_CODE_MAX || *ptx_bytes > CNCUBIN_PTX_MAX)
		return CNCUBIN_E_LIMIT;
	return CNCUBIN_OK;
}

/* Time: O(header).  Space: O(1). */
enum cncubin_error
cncubin_total_size(const uint8_t *data, size_t avail, size_t *total)
{
	struct cncubin_info info;
	unsigned long ptx_bytes, code_bytes;
	size_t pos = 0;
	enum cncubin_error err;

	err = read_header(data, avail, &info, &pos, &ptx_bytes, &code_bytes);
	if (err != CNCUBIN_OK)
		return err;
	*total = pos + (size_t)code_bytes + (size_t)ptx_bytes;
	return CNCUBIN_OK;
}

/* Time: O(bytes) for the digests.  Space: O(1). */
enum cncubin_error
cncubin_open(const uint8_t *data, size_t size, struct cncubin_info *info)
{
	unsigned long ptx_bytes, code_bytes;
	size_t pos = 0;
	enum cncubin_error err;

	err = read_header(data, size, info, &pos, &ptx_bytes, &code_bytes);
	if (err != CNCUBIN_OK)
		return err;
	if (!in_range(pos, code_bytes, size) ||
	    size - pos - code_bytes != ptx_bytes || ptx_bytes == 0)
		return CNCUBIN_E_SIZES;
	info->code_offset = pos;
	info->code_bytes = (size_t)code_bytes;
	info->ptx_offset = pos + (size_t)code_bytes;
	info->ptx_bytes = (size_t)ptx_bytes;
	if (!digest_matches(data + info->ptx_offset, info->ptx_bytes,
	    info->ptx_sha256))
		return CNCUBIN_E_PTX_SHA;
	if (!digest_matches(data + info->code_offset, info->code_bytes,
	    info->code_sha256))
		return CNCUBIN_E_CODE_SHA;
	if (info->code_bytes > 0)
		return cncubin_answer_entries(data + info->code_offset,
		    info->code_bytes, NULL, NULL);
	return CNCUBIN_OK;
}

/* One line of the answer at pos, without its newline, or -1. */
static long
answer_line(const uint8_t *a, size_t size, size_t pos, char *out,
    size_t out_size)
{
	size_t i;

	for (i = pos; i < size; i++)
		if (a[i] == '\n') {
			if (i - pos >= out_size)
				return -1;
			memcpy(out, a + pos, i - pos);
			out[i - pos] = '\0';
			return (long)(i - pos) + 1;
		}
	return -1;
}

/* One decimal field of an entry line: digits only, then a blank or the end.
 * The position moves past it and its blank. */
static int
entry_number(const char **at, unsigned long *value)
{
	const char *p = *at;
	size_t digits = 0;

	*value = 0;
	while (*p >= '0' && *p <= '9' && digits < CNCUBIN_NUMBER_DIGITS_MAX) {
		*value = *value * 10 + (unsigned long)(*p++ - '0');
		digits++;
	}
	if (digits == 0 || (*p != ' ' && *p != '\0'))
		return -1;
	*at = *p == ' ' ? p + 1 : p;
	return 0;
}

/* "entry NAME BYTES REGISTERS SHARED LOCAL" (and, in version 2, the bytes of
 * the constant data), and nothing after it. */
static int
entry_parse(const char *line, int version, struct cncubin_entry *e)
{
	const char *p = line + sizeof(CNCUBIN_ENTRY_PREFIX) - 1, *blank;
	size_t n;

	if (strncmp(line, CNCUBIN_ENTRY_PREFIX,
	    sizeof(CNCUBIN_ENTRY_PREFIX) - 1) != 0)
		return -1;
	blank = strchr(p, ' ');
	if (blank == NULL || blank == p)
		return -1;
	n = (size_t)(blank - p);
	if (n > CNCUBIN_NAME_MAX)
		return -1;
	memcpy(e->name, p, n);
	e->name[n] = '\0';
	p = blank + 1;
	if (entry_number(&p, &e->code_bytes) != 0 ||
	    entry_number(&p, &e->gprs) != 0 ||
	    entry_number(&p, &e->shared_bytes) != 0 ||
	    entry_number(&p, &e->local_bytes) != 0)
		return -1;
	e->const_bytes = 0;
	if (version == 2 && entry_number(&p, &e->const_bytes) != 0)
		return -1;
	if (*p != '\0' || e->const_bytes > CNCUBIN_CONST_MAX)
		return -1;
	return e->code_bytes == 0 || e->code_bytes > CNCUBIN_CODE_MAX ||
	    e->gprs > CNCUBIN_GPRS_MAX ? -1 : 0;
}

/* One line "WORD [NAME] N..." of the module block: single spaces, decimal
 * digits only; the name (when asked for) has no blank.  0, or -1. */
static int
block_fields(const char *line, const char *word, int named,
    unsigned long *n, unsigned count)
{
	const char *p = line + strlen(word);
	unsigned i;

	if (strncmp(line, word, strlen(word)) != 0 || *p != ' ')
		return -1;
	p++;
	if (named) {
		const char *blank = strchr(p, ' ');

		if (blank == NULL || blank == p ||
		    (size_t)(blank - p) > CNCUBIN_NAME_MAX)
			return -1;
		p = blank + 1;
	}
	for (i = 0; i < count; i++) {
		const char *q = p;

		if (entry_number(&q, &n[i]) != 0 || (i + 1 < count) !=
		    (q > p && q[-1] == ' '))
			return -1;
		p = q;
	}
	return *p == '\0' ? 0 : -1;
}

/* The names of the module block seen so far: an open-addressing set of the
 * places of the names in the answer, so that a name twice is found without
 * a scan of all of them.  at is the byte after "var " of the line, 0 for a
 * free slot (the first line of an answer is the magic, so no name is there). */
struct name_set {
	struct name_slot {
		size_t at;
		size_t len;
	} *slots;
	size_t mask;
};

/* Add the name at a place to the set; 0, or -1 when it is there already. */
static int
name_add(struct name_set *set, const uint8_t *a, size_t at, size_t len)
{
	size_t h = 14695981039346656037ULL, i;

	for (i = 0; i < len; i++)
		h = (h ^ a[at + i]) * 1099511628211ULL;
	for (i = h & set->mask; set->slots[i].at != 0; i = (i + 1) & set->mask)
		if (set->slots[i].len == len &&
		    memcmp(a + set->slots[i].at, a + at, len) == 0)
			return -1;
	set->slots[i].at = at;
	set->slots[i].len = len;
	return 0;
}

/* One var line of the module block against the region: in order, inside it,
 * of a name that is new, and with no values or all of them.  The bytes are
 * skipped.  0, or -1. */
static int
var_block(const uint8_t *a, size_t size, size_t *pos, const unsigned long *m,
    unsigned long *end, struct name_set *names)
{
	unsigned long v[3];
	char line[512];
	size_t at = *pos + sizeof("var ") - 1;
	long len;

	len = answer_line(a, size, *pos, line, sizeof(line));
	if (len < 0 || block_fields(line, "var", 1, v, 3) != 0)
		return -1;
	*pos += (size_t)len;
	if (v[1] == 0 || v[0] < *end || v[0] > m[0] || v[1] > m[0] - v[0] ||
	    (v[2] != 0 && v[2] != v[1]))
		return -1;
	/* block_fields has seen the name: it ends at the next blank */
	if (name_add(names, a, at, strcspn(line + sizeof("var ") - 1, " ")) != 0)
		return -1;
	*end = v[0] + v[1];
	if (v[2] == 0)
		return 0;
	if (v[2] > size - *pos || size - *pos - v[2] < 1 ||
	    a[*pos + v[2]] != '\n')
		return -1;
	*pos += v[2] + 1;
	return 0;
}

/* The module data region of a version 2 answer: the module line and its var
 * lines (a var with values is followed by that many bytes and a newline).
 * The variables lie in order inside the region and do not overlap.  The
 * position moves past the block; 0, or -1. */
static int
module_block(const uint8_t *a, size_t size, size_t *pos, const char *first)
{
	unsigned long m[3], end = 0, i;
	struct name_set names;
	int rc = 0;

	if (block_fields(first, "module", 0, m, 3) != 0 || m[0] == 0 ||
	    m[0] > CNCUBIN_MODULE_MAX || m[1] == 0 || m[1] > CNCUBIN_ALIGN_MAX ||
	    (m[1] & (m[1] - 1)) != 0 || m[2] == 0 || m[2] > CNCUBIN_VARS_MAX)
		return -1;
	/* twice the variables, rounded to a power of two: never full */
	for (names.mask = 1; names.mask < 2 * m[2]; names.mask <<= 1)
		;
	names.slots = calloc(names.mask, sizeof(*names.slots));
	if (names.slots == NULL)
		return -1;
	names.mask--;
	for (i = 0; rc == 0 && i < m[2]; i++)
		rc = var_block(a, size, pos, m, &end, &names);
	free(names.slots);
	return rc;
}

/* Keep one entry in the list the caller asked for. */
static int
entry_keep(struct cncubin_entry **list, size_t *count, size_t *cap,
    const struct cncubin_entry *e)
{
	struct cncubin_entry *grown;

	if (*count == *cap) {
		*cap = *cap == 0 ? 8 : *cap * 2;
		grown = realloc(*list, *cap * sizeof(**list));
		if (grown == NULL)
			return -1;
		*list = grown;
	}
	(*list)[(*count)++] = *e;
	return 0;
}

/* The magic line of an answer, and the module block that may follow it in
 * version 2.  The version, or 0 when the head is not good; pos moves past
 * what was read. */
static int
answer_head(const uint8_t *answer, size_t size, size_t *pos)
{
	char line[512];
	long len;
	int version;

	len = answer_line(answer, size, 0, line, sizeof(line));
	if (len < 0 || (strcmp(line, "NVPTXIMG 1") != 0 &&
	    strcmp(line, "NVPTXIMG 2") != 0))
		return 0;
	version = line[sizeof("NVPTXIMG ") - 1] - '0';
	*pos = (size_t)len;
	if (version != 2 || *pos >= size)
		return version;
	len = answer_line(answer, size, *pos, line, sizeof(line));
	if (len < 0 || strncmp(line, "module ", 7) != 0)
		return version;
	*pos += (size_t)len;
	return module_block(answer, size, pos, line) == 0 ? version : 0;
}

/* The entry whose line was read, checked against the bytes after it; pos
 * moves past its code and, in version 2, its constant data.  0, or -1. */
static int
entry_bytes(const uint8_t *answer, size_t size, size_t *pos, int version,
    const struct cncubin_entry *e)
{
	if (e->code_bytes > size - *pos || size - *pos - e->code_bytes < 1 ||
	    answer[*pos + e->code_bytes] != '\n')
		return -1;
	*pos += e->code_bytes + 1;
	if (version != 2)
		return 0;
	if (e->const_bytes > size - *pos || size - *pos - e->const_bytes < 1 ||
	    answer[*pos + e->const_bytes] != '\n')
		return -1;
	*pos += e->const_bytes + 1;
	return 0;
}

/* Time: O(answer bytes).  Space: O(kernels). */
enum cncubin_error
cncubin_answer_entries(const uint8_t *answer, size_t size,
    struct cncubin_entry **entries, size_t *count)
{
	char line[512];
	struct cncubin_entry e, *list = NULL;
	size_t pos = 0, n = 0, cap = 0;
	long len;
	int ended = 0, version;
	enum cncubin_error err = CNCUBIN_E_ANSWER;

	version = answer_head(answer, size, &pos);
	if (version == 0)
		goto out;
	while (pos < size) {
		len = answer_line(answer, size, pos, line, sizeof(line));
		if (len < 0)
			goto out;
		pos += (size_t)len;
		if (strcmp(line, "end") == 0) {
			ended = 1;
			break;
		}
		if (entry_parse(line, version, &e) != 0 ||
		    entry_bytes(answer, size, &pos, version, &e) != 0)
			goto out;
		if (entries != NULL && entry_keep(&list, &n, &cap, &e) != 0) {
			err = CNCUBIN_E_NOMEM;
			goto out;
		}
	}
	if (!ended || pos != size)
		goto out;
	err = CNCUBIN_OK;
	if (entries != NULL) {
		*entries = list;
		*count = n;
		list = NULL;
	}
out:
	free(list);
	return err;
}
