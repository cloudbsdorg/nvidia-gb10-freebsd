/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The container of a fat binary: the bytes the registration hands over, and
 * the PTX image inside them.  Two formats are read: the OffloadBinary
 * container (LLVM's layout, version 2) that clang's CUDA driver builds with
 * this SDK's fatbinary, and the older text container of this SDK.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"
#include "cncubin.h"
#include "cudart_internal.h"
#include "cudart_register_internal.h"

#define CUDART_FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"
#define CUDART_FATBIN_TERMINATOR "---\n"
/* The header of a fat binary is bounded; the scan of it stops there. */
#define CUDART_FATBIN_HEADER_LIMIT (64 * 1024)
/* The longest header line and the largest PTX image the runtime accepts; the
 * image limit is the one the driver holds. */
#define CUDART_FATBIN_LINE_LIMIT 256
#define CUDART_FATBIN_PTX_DEFAULT_LIMIT (256UL * 1024 * 1024)
#ifdef CUDA_NATIVE_TESTING
/* A test lowers the cap to reach the oversized-image path without an image
 * of that size; zero is a cap of zero, and the reset restores the default.
 * Declared in cudart_internal.h under the same macro. */
static unsigned long ptx_limit = CUDART_FATBIN_PTX_DEFAULT_LIMIT;
#define CUDART_FATBIN_PTX_LIMIT ptx_limit
void
cudart_test_set_ptx_limit(unsigned long limit)
{
	ptx_limit = limit;
}

void
cudart_test_reset_ptx_limit(void)
{
	ptx_limit = CUDART_FATBIN_PTX_DEFAULT_LIMIT;
}
#else
#define CUDART_FATBIN_PTX_LIMIT CUDART_FATBIN_PTX_DEFAULT_LIMIT
#endif

/*
 * The members of the container of this SDK: a magic line, one line per
 * member ("member kind=K sm=N size=B sha256=H"), and a terminator line; the
 * images follow, one after the other, each as long as its line says.  The
 * runtime counts the members of the header and finds the first PTX image: it
 * is the one the driver can load.  The images are never read here beyond the
 * PTX one, and that one is copied by the caller.
 */
static int
container_parse(const char *data, size_t bound, unsigned *members,
    size_t *ptx_offset, size_t *ptx_length)
{
	size_t used = sizeof(CUDART_FATBIN_MAGIC) - 1;
	const char *line = data + used;
	size_t payload = 0;
	unsigned count = 0;
	int have_ptx = 0;

	*ptx_offset = 0;
	*ptx_length = 0;
	for (;;) {
		size_t limit = CUDART_FATBIN_HEADER_LIMIT - used;
		const char *newline;
		size_t length, offset;
		int nul = 0;

		/* Where the object that holds the container ends, the scan
		 * ends. */
		if (limit > (used < bound ? bound - used : 0))
			limit = used < bound ? bound - used : 0;
		if (limit == 0)
			return (-1);
		newline = memchr(line, '\n', limit);
		if (newline == NULL)
			return (-1);
		length = (size_t)(newline - line) + 1;
		for (offset = 0; offset < length; offset++)
			if (line[offset] == '\0') {
				nul = 1;
				break;
			}
		if (nul)
			return (-1);
		if (length == sizeof(CUDART_FATBIN_TERMINATOR) - 1 &&
		    memcmp(line, CUDART_FATBIN_TERMINATOR, length) == 0) {
			*members = count;
			if (have_ptx)
				*ptx_offset += used + length;
			return (0);
		}
		{
			char text[CUDART_FATBIN_LINE_LIMIT];
			char kind[16];
			unsigned long long size;

			if (length >= sizeof(text))
				return (-1);
			memcpy(text, line, length - 1);
			text[length - 1] = '\0';
			if (sscanf(text, "member kind=%15s sm=%*u size=%llu",
			    kind, &size) != 2)
				return (-1);
			if (size > CUDART_FATBIN_PTX_LIMIT)
				return (-1);
			if (!have_ptx && strcmp(kind, "ptx") == 0 && size > 0) {
				have_ptx = 1;
				*ptx_offset = payload;
				*ptx_length = (size_t)size;
			}
			payload += (size_t)size;
		}
		count++;
		used += length;
		line = newline + 1;
	}
}


/* Keep the reason a member was skipped, the first of the strongest kind: a
 * member that is not PTX at all is the weakest reason, and the reason of a
 * PTX member that was refused replaces it.  The text of a member is data of
 * the container, so it is cut to printable characters. */
static void
skip(struct cudart_container_info *info, uint64_t index, const char *what,
    const char *detail, int weak)
{
	size_t at;

	info->skipped++;
	/* A member that is not PTX at all is the weakest reason: a PTX member
	 * that was refused explains more and takes its place. */
	if (info->skip_reason[0] != '\0' && (weak || !info->skip_weak))
		return;
	info->skip_weak = weak;
	snprintf(info->skip_reason, sizeof(info->skip_reason),
	    "member %u %s %.48s", (unsigned)index, what, detail);
	for (at = 0; info->skip_reason[at] != '\0'; at++)
		if ((unsigned char)info->skip_reason[at] < 0x20 ||
		    (unsigned char)info->skip_reason[at] > 0x7e)
			info->skip_reason[at] = '?';
}

/* Keep one PTX member: its capability is read from its target, and a target that cannot be read (or one more member than the runtime
 * holds) leaves it out, so that it is never taken for a PTX of every capability.  The first kept is also in the fields of the first. */
static int
ptx_member_add(struct cudart_container_info *info, const struct cnfatbin_member *member)
{
	struct cudart_ptx_ref *ref;
	unsigned sm = 0;
	char suffix = 0;

	if (cncubin_parse_arch(member->arch, &sm, &suffix) != 0 || info->ptx_count >= CUDART_MAX_PTX)
		return (-1);
	ref = &info->ptx[info->ptx_count++];
	ref->offset = (size_t)member->image_offset;
	ref->length = (size_t)member->image_size;
	ref->sm = sm;
	ref->suffix = suffix;
	if (info->ptx_count == 1) {
		info->ptx_offset = ref->offset;
		info->ptx_length = ref->length;
		info->ptx_sm = sm;
		info->ptx_suffix = suffix;
	}
	return (0);
}

/*
 * The OffloadBinary container (LLVM's layout, version 2) that clang's CUDA
 * driver builds with this SDK's fatbinary: the reader of the SDK checks the
 * header, the entries table, every string and every image against the size
 * given, and the digest of every member that has one.  The runtime then
 * takes the first PTX member of the nvptx64 triple; the driver loads PTX
 * only.  A member of another triple, or of an offload kind that is not
 * CUDA is refused by the reader.
 */
int
cudart_offload_scan(const void *data, size_t size,
    struct cudart_container_info *info)
{
	struct cnfatbin_container container;
	enum cnfatbin_error err;
	uint64_t i;

	memset(info, 0, sizeof(*info));
	if (data == NULL) {
		snprintf(info->error, sizeof(info->error),
		    "the fat binary carries no data");
		return (-1);
	}
	err = cnfatbin_open(data, size, &container);
	if (err != CNFATBIN_OK) {
		snprintf(info->error, sizeof(info->error),
		    "the OffloadBinary container is refused: %s",
		    cnfatbin_strerror(err));
		return (-1);
	}
	if (container.entries_count == 0) {
		cnfatbin_close(&container);
		snprintf(info->error, sizeof(info->error),
		    "the OffloadBinary container holds no members");
		return (-1);
	}
	info->members = (unsigned)container.entries_count;
	for (i = 0; i < container.entries_count; i++) {
		const struct cnfatbin_member *member = &container.members[i];
		int is_ptx;

		if (strcmp(member->triple, CNFATBIN_TRIPLE) != 0) {
			skip(info, i, "is for the triple", member->triple, 0);
			continue;
		}
		is_ptx = member->image_kind == CNFATBIN_IMG_PTX ||
		    (member->image_kind == CNFATBIN_IMG_NONE &&
		    member->has_format &&
		    strcmp(member->format, CNFATBIN_FORMAT_PTX) == 0);
		if (!is_ptx) {
			skip(info, i, "is not PTX, its kind is",
			    cnfatbin_image_kind_name(member->image_kind), 1);
			continue;
		}
		if (member->image_size == 0) {
			skip(info, i, "is PTX with", "no bytes", 0);
			continue;
		}
		/* The reader checked the range; the limit of the driver is
		 * the runtime's own, and a member over it is passed by. */
		if (member->image_size > CUDART_FATBIN_PTX_LIMIT) {
			char detail[48];

			snprintf(detail, sizeof(detail), "%llu bytes, over %lu",
			    (unsigned long long)member->image_size,
			    CUDART_FATBIN_PTX_LIMIT);
			skip(info, i, "is PTX of", detail, 0);
			continue;
		}
		if (member->image_offset > size ||
		    member->image_size > size - member->image_offset) {
			cnfatbin_close(&container);
			snprintf(info->error, sizeof(info->error),
			    "the PTX image of member %u is outside the "
			    "container; regenerate the fat binary",
			    (unsigned)i);
			return (-1);
		}
		if (ptx_member_add(info, member) != 0)
			skip(info, i, "is PTX the runtime cannot use:", member->arch, 0);
	}
	cnfatbin_close(&container);
	return (0);
}

/* Add a word to the line that names the members, cut where it ends. */
static void
summary_add(struct cudart_container_info *info, const char *text)
{
	static const char more[] = ", ...";
	size_t used = strlen(info->summary), room = sizeof(info->summary);

	/* The word fits with the mark that says more follows, or the mark
	 * takes its place: the list never ends as if it were whole. */
	if (used + strlen(text) + 2 + sizeof(more) > room) {
		if (used + sizeof(more) <= room &&
		    strstr(info->summary, "...") == NULL)
			snprintf(info->summary + used, room - used, "%s", more);
		return;
	}
	snprintf(info->summary + used, room - used, "%s%s",
	    used > 0 ? ", " : "", text);
}

/* One member that is loadable compiled code: a cuda-native cubin for the
 * nvptx64 triple.  Its bytes must be inside the container and the cubin must
 * check out whole; the architecture is the one of its header, and the
 * member must say the same, or the member is not loaded. */
static int
member_is_cubin(const struct cnfatbin_container *container,
    const struct cnfatbin_member *member, unsigned *sm)
{
	struct cncubin_info cubin;
	unsigned member_sm;
	char member_suffix;

	if (strcmp(member->triple, CNFATBIN_TRIPLE) != 0 ||
	    member->image_kind != CNFATBIN_IMG_CUBIN ||
	    member->image_size > CUDART_FATBIN_PTX_LIMIT ||
	    member->image_offset > container->size ||
	    member->image_size > container->size - member->image_offset)
		return (0);
	if (cncubin_open(container->data + member->image_offset,
	    (size_t)member->image_size, &cubin) != CNCUBIN_OK)
		return (0);
	if (cncubin_parse_arch(member->arch, &member_sm, &member_suffix) != 0 ||
	    member_sm != cubin.sm || member_suffix != cubin.suffix)
		return (0);
	*sm = cubin.sm;
	return (1);
}

/*
 * Every compiled member the runtime can load, and a line naming every member
 * for the refusal that lists them.  This is a second pass over the members:
 * the scan above stops at the first PTX member, the cubins may come before
 * or after it.  Time: O(members).  Space: O(1).
 */
static int
collect_cubins(const void *data, size_t size,
    struct cudart_container_info *info)
{
	struct cnfatbin_container container;
	uint64_t i;
	unsigned sm;

	info->cubin_count = 0;
	info->summary[0] = '\0';
	if (cnfatbin_open(data, size, &container) != CNFATBIN_OK)
		return (0);
	for (i = 0; i < container.entries_count; i++) {
		const struct cnfatbin_member *member = &container.members[i];
		char word[64];

		snprintf(word, sizeof(word), "%s %.24s",
		    cnfatbin_image_kind_name(member->image_kind),
		    member->arch[0] != '\0' ? member->arch : "-");
		summary_add(info, word);
		if (member_is_cubin(&container, member, &sm)) {
			if (info->cubin_count >= CUDART_MAX_CUBINS) {
				cnfatbin_close(&container);
				return (-1);
			}
			info->cubins[info->cubin_count].sm = sm;
			info->cubins[info->cubin_count].offset =
			    (size_t)member->image_offset;
			info->cubins[info->cubin_count].length =
			    (size_t)member->image_size;
			info->cubin_count++;
		}
	}
	cnfatbin_close(&container);
	return (0);
}

void **
cudart_fatbin_refused(const char *reason)
{
	fprintf(stderr, "libcudart: %s; the fat binary was not registered\n",
	    reason);
	cudart_trace_refused(reason);
	return (NULL);
}

/* The magic line of the legacy container; the caller has checked that the
 * object holds all of it. */
static int
legacy_magic(const void *data)
{
	const unsigned char *p = data;
	size_t i;

	for (i = 0; i < sizeof(CUDART_FATBIN_MAGIC) - 1; i++)
		if (p[i] != (unsigned char)CUDART_FATBIN_MAGIC[i])
			return (0);
	return (1);
}

/*
 * Read the container the wrapper points at, whichever of the two formats it
 * is in: the members, and where the PTX image is.  The reason of a refusal
 * is written to reason.  Time: O(members).  Space: O(1).
 */
static int
read_offload(const void *data, size_t bound, struct cudart_container_info *out, char *reason, size_t reason_size)
{
	uint64_t claimed = 0;
	/* The container names its own length, but a length is not a bound: the bytes the pointer names end where the object that holds
	 * it ends. */
	enum cnfatbin_error peek = cnfatbin_peek_size(data, bound, &claimed);

	if (peek != CNFATBIN_OK) {
		snprintf(reason, reason_size, "the OffloadBinary container is refused: %s", cnfatbin_strerror(peek));
		return (-1);
	}
	if (claimed > bound) {
		snprintf(reason, reason_size, "the OffloadBinary container claims more bytes than its object holds");
		return (-1);
	}
	if (cudart_offload_scan(data, (size_t)claimed, out) != 0) {
		snprintf(reason, reason_size, "%s", out->error);
		return (-1);
	}
	if (collect_cubins(data, (size_t)claimed, out) != 0) {
		snprintf(reason, reason_size, "the fat binary holds more than %d cuda-native cubins", CUDART_MAX_CUBINS);
		return (-1);
	}
	if (out->ptx_count == 0 && out->cubin_count == 0)
		fprintf(stderr, "libcudart: no PTX member for nvptx64-nvidia-cuda: %s; the fat binary needs PTX for that triple, within "
		    "the size the runtime takes\n", out->skipped > 0 ? out->skip_reason : "the container holds none");
	return (0);
}

int
cudart_container_read(const void *data, struct cudart_container_info *out,
    char *reason, size_t reason_size)
{
	unsigned members = 0;
	size_t ptx_offset = 0, ptx_length = 0, bound;

	memset(out, 0, sizeof(*out));
	bound = cnfatbin_bound(data);
	/* Nothing says where memory of no loaded object and no registered
	 * mapping ends: no byte of it is read. */
	if (bound == 0) {
		snprintf(reason, reason_size, "%s", "the fat binary is not in "
		    "a loaded object and its memory was not registered with "
		    "cnfatbin_register_mapping()");
		return (-1);
	}
	if (bound >= CNFATBIN_HEADER_SIZE && cnfatbin_has_magic(data, bound))
		return (read_offload(data, bound, out, reason, reason_size));
	if (bound < sizeof(CUDART_FATBIN_MAGIC) - 1 || !legacy_magic(data)) {
		snprintf(reason, reason_size, "%s", "the fat binary data is not "
		    "a container of this SDK; rebuild it with fatbinary");
		return (-1);
	}
	if (container_parse(data, bound, &members, &ptx_offset, &ptx_length) != 0 || ptx_offset > bound ||
	    ptx_length > bound - ptx_offset) {
		snprintf(reason, reason_size, "%s", "the fat binary header does not end where it must");
		return (-1);
	}
	out->members = members;
	out->ptx_offset = ptx_offset;
	out->ptx_length = ptx_length;
	/* The old container does not say what its PTX is for: capability 0 (the driver decides). */
	if (ptx_length > 0) {
		out->ptx_count = 1;
		out->ptx[0] = (struct cudart_ptx_ref){ ptx_offset, ptx_length, 0, 0 };
	}
	return (0);
}
