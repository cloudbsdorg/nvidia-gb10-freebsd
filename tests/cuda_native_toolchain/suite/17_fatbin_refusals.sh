#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 17 of 18: fatbin refusals
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# A tiny host C program drives both rejected wrapper cases independently, so
# each run must produce exactly one diagnostic and a NULL registration handle.
cat >"$W/bad_fatbin.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "cnfatbin.h"
struct wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};
extern void **__cudaRegisterFatBinary(void *);
extern int __cudaRegisterFunction(void **, const void *, const char *, const char *, int, void *, void *, void *, void *, void *);
extern void __cudaRegisterFatBinaryEnd(void **);
extern void __cudaUnregisterFatBinary(void **);
static void
put_le16(uint8_t *p, uint16_t value)
{
	int i;

	for (i = 0; i < 2; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
static void
put_le32(uint8_t *p, uint32_t value)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
static void
put_le64(uint8_t *p, uint64_t value)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
/* One container with one PTX member, written by the writer the runtime uses. */
static uint8_t *
good_container(size_t *size)
{
	static const char ptx[] = ".target sm_120\n";
	struct cnfatbin_input input;
	uint8_t *buffer = NULL;

	memset(&input, 0, sizeof(input));
	input.kind = CNFATBIN_KIND_PTX;
	input.sm = 120;
	input.data = (const uint8_t *)ptx;
	input.size = sizeof(ptx) - 1;
	if (cnfatbin_write(&input, 1, &buffer, size) != CNFATBIN_OK)
		return NULL;
	return buffer;
}
/* The size of a page, or zero when the host will not say. */
static size_t
page_size(void)
{
	long value = sysconf(_SC_PAGESIZE);

	return value > 0 ? (size_t)value : 0;
}
/*
 * Two pages, the second one protected, so that a read past the first page
 * faults.  A container of "size" bytes goes at the end of the first page:
 * it ends exactly at the boundary between the pages.
 */
static char *
guarded_mapping(size_t page, size_t size, const void **data)
{
	char *mapping = mmap(NULL, page * 2, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (mapping == MAP_FAILED)
		return NULL;
	if (mprotect(mapping + page, page, PROT_NONE) != 0) {
		munmap(mapping, page * 2);
		return NULL;
	}
	*data = mapping + page - size;
	return mapping;
}
/*
 * Tell the reader where the mapping ends, so that it can bound the reads it
 * makes there.  A container in a mapping of a program's own is in no loaded
 * object, so without this the reader cannot know how far it may read.
 */
static int
register_mapping(void *base, size_t length)
{
#if defined(CNFATBIN_HAVE_MAPPING_HOOK)
	return cnfatbin_register_mapping(base, length);
#else
	(void)base;
	(void)length;
	return 0;
#endif
}
/* A complete container that ends at a protected page boundary. */
static const char *
guard_page_fatbin(void)
{
	size_t size = 0;
	uint8_t *container = good_container(&size);
	size_t page = page_size();
	const void *data;
	char *mapping;

	if (container == NULL || page == 0)
		return NULL;
	if (size > page)
		return NULL;
	mapping = guarded_mapping(page, size, &data);
	if (mapping == NULL)
		return NULL;
	memcpy((void *)data, container, size);
	free(container);
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A container header that lies about its length: it claims a megabyte over
 * a hundred bytes that end at a protected page.  A reader that trusts the
 * header reads the string table past the page; a reader that bounds its
 * reads refuses the container.
 */
static const char *
lying_header_fatbin(size_t page)
{
	uint8_t header[100];
	uint8_t *entry;
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	put_le32(header + 4, 2);		/* the version */
	put_le64(header + 8, 1024 * 1024);	/* the length it claims */
	put_le64(header + 16, 32);		/* the entries table */
	put_le64(header + 24, 1);		/* one entry */
	entry = header + 32;
	put_le16(entry, 5);			/* a PTX image */
	put_le16(entry + 2, 2);		/* a CUDA member */
	put_le64(entry + 8, 1024 * 1024 - 24);	/* the string table */
	put_le64(entry + 16, 1);		/* one string */
	put_le64(entry + 24, 0);		/* no image */
	put_le64(entry + 32, 0);
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A header that ends at a protected page and claims sixteen megabytes with
 * one entry: the entry table is the first byte of the protected page.
 */
static const char *
page_header_fatbin(size_t page)
{
	uint8_t header[32];
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	put_le32(header + 4, 2);
	put_le64(header + 8, 16 * 1024 * 1024);
	put_le64(header + 16, 32);
	put_le64(header + 24, 1);
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A container in a mapping of the program's own that the program never
 * registered: the pointer is in no loaded object, so the reader has no
 * bound for it and must refuse it rather than read it.
 */
static const char *
unregistered_fatbin(void)
{
	size_t size = 0;
	uint8_t *container = good_container(&size);
	size_t page = page_size();
	char *mapping;

	if (container == NULL || page == 0 || size > page) {
		free(container);
		return NULL;
	}
	mapping = mmap(NULL, page, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (mapping == MAP_FAILED) {
		free(container);
		return NULL;
	}
	memcpy(mapping, container, size);
	free(container);
	return mapping;
}
/*
 * Eight bytes before a protected page: not even a whole header fits there,
 * and the length in the header is not there to be read either.
 */
static const char *
short_mapping_fatbin(size_t page)
{
	uint8_t header[8];
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
int
main(int argc, char **argv)
{
	struct wrapper wrapper = { 0x466243b1, 1, NULL, NULL };
	uint8_t *container = NULL;
	size_t size = 0;
	void **handle;

	if (argc != 2)
		return 2;
	if (strcmp(argv[1], "null-data") == 0)
		wrapper.data = NULL;
	else if (strcmp(argv[1], "guard-page") == 0)
		wrapper.data = guard_page_fatbin();
	else if (strcmp(argv[1], "lying-header") == 0)
		wrapper.data = lying_header_fatbin(page_size());
	else if (strcmp(argv[1], "page-header") == 0)
		wrapper.data = page_header_fatbin(page_size());
	else if (strcmp(argv[1], "short-mapping") == 0)
		wrapper.data = short_mapping_fatbin(page_size());
	else if (strcmp(argv[1], "unregistered") == 0)
		wrapper.data = unregistered_fatbin();
	else if (strcmp(argv[1], "bad-magic") == 0 ||
	    strcmp(argv[1], "bad-data") == 0 ||
	    strcmp(argv[1], "bad-header") == 0 ||
	    strcmp(argv[1], "bad-member") == 0 ||
	    strcmp(argv[1], "too-many-members") == 0 ||
	    strcmp(argv[1], "oversized-header") == 0 ||
	    strcmp(argv[1], "short-size") == 0) {
		container = good_container(&size);
		if (container == NULL)
			return 2;
		if (strcmp(argv[1], "bad-magic") == 0)
			wrapper.magic = 0;
		else if (strcmp(argv[1], "bad-data") == 0)
			container[1] ^= 0xff;
		else if (strcmp(argv[1], "bad-header") == 0)
			put_le32(container + 4, 3);
		else if (strcmp(argv[1], "bad-member") == 0)
			container[32] = 1;
		else if (strcmp(argv[1], "too-many-members") == 0)
			put_le64(container + 24, 5000);
		else if (strcmp(argv[1], "oversized-header") == 0)
			put_le64(container + 8, UINT64_C(1) << 40);
		else
			put_le64(container + 8, 0);
		wrapper.data = container;
		if (register_mapping(container, size) != 0)
			return 2;
	} else
		return 2;
	if (wrapper.data == NULL && strcmp(argv[1], "null-data") != 0)
		return 2;
	handle = __cudaRegisterFatBinary(&wrapper);
	if (strcmp(argv[1], "guard-page") == 0) {
		if (handle == NULL)
			return 1;
		__cudaUnregisterFatBinary(handle);
		return 0;
	}
	if (handle == NULL && getenv("CUDA_NATIVE_STUB_TRACE") != NULL) {
		int refused = __cudaRegisterFunction(NULL, NULL, NULL, "orphan", 0,
		    NULL, NULL, NULL, NULL, NULL);
		__cudaRegisterFatBinaryEnd(NULL);
		__cudaUnregisterFatBinary(NULL);
		free(container);
		return refused != 0 ? 0 : 1;
	}
	free(container);
	return handle == NULL ? 0 : 1;
}
EOF
"$LLVM/bin/clang" -std=c11 -Wall -Wextra -Werror -I"$CN/fatbin" \
    "$W/bad_fatbin.c" \
    -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart -o "$W/bad_fatbin" \
    >"$W/bad-fatbin-build.out" 2>&1
expect_rc "the bad-fatbin refusal fixture links against libcudart-stub" $? 0
# Time: O(number of bad wrapper cases).  Space: O(one diagnostic).
for case_name in bad-magic bad-data bad-header bad-member null-data too-many-members oversized-header short-size lying-header page-header short-mapping unregistered; do
	expected_reason=
	case $case_name in
	bad-data) expected_reason='invalid cuda-native fatbin data magic' ;;
	bad-header) expected_reason='unknown container version' ;;
	bad-member) expected_reason='a member has an image kind other than PTX, cubin or none' ;;
	too-many-members) expected_reason='too many entries in the container' ;;
	oversized-header) expected_reason='cuda-native fatbin is larger than the limit' ;;
	short-size) expected_reason='cuda-native fatbin is shorter than its header' ;;
	lying-header) expected_reason='container size is larger than the input' ;;
	page-header) expected_reason='container size is larger than the input' ;;
	short-mapping) expected_reason='cuda-native fatbin is shorter than its header' ;;
	unregistered) expected_reason='cuda-native fatbin data is not inside a loaded object' ;;
	esac
	(ulimit -c 0; "$W/bad_fatbin" "$case_name") >"$W/$case_name.out" 2>"$W/$case_name.err"
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$case_name.out" ] &&
	    [ "$(wc -l <"$W/$case_name.err")" -eq 1 ] &&
	    grep -q '^libcudart-stub: ' "$W/$case_name.err" &&
	    grep -q 'rebuild' "$W/$case_name.err" &&
	    grep -Fq -- '--cuda-path=' "$W/$case_name.err"
	check_rc=$?
	if [ -n "$expected_reason" ] && ! grep -Fq "$expected_reason" "$W/$case_name.err"; then
		check_rc=1
	fi
	expect_rc "__cudaRegisterFatBinary refuses $case_name with NULL and one stderr line" $check_rc 0
done

# A complete fatbin ends at a protected page boundary.  No scan may look for a
# terminator in the NUL-free payload or beyond the final payload byte.
(ulimit -c 0; "$W/bad_fatbin" guard-page) \
    >"$W/guard-page.out" 2>"$W/guard-page.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/guard-page.out" ] && [ ! -s "$W/guard-page.err" ]
expect_rc "a valid fatbin ending at a guard page registers without an overread" $? 0

# The bound is what keeps the stub from reading past the bytes the pointer
# names.  A stub that takes the length in the header for a bound reads the
# string table of the lying header out of the protected page and dies on the
# signal; the stub with the bound refuses it and lives.  Without this the
# guard-page case above would pass on a stub that reads out of bounds.
cp -R "$CN" "$W/cn-unbounded"
sed -i '' 's/bound = cnfatbin_bound(data);/bound = CNFATBIN_MAX_SIZE;/' \
    "$W/cn-unbounded/libcudart-stub/cudart_stub.c"
"$LLVM/bin/clang" -std=c11 -Wall -Wextra -Werror -I"$W/cn-unbounded/fatbin" \
    -I"$W/cn-unbounded/libcudart-stub" "$W/bad_fatbin.c" \
    "$W/cn-unbounded/libcudart-stub/cudart_stub.c" \
    "$W/cn-unbounded"/fatbin/cnfatbin*.c -lmd \
    -o "$W/bad_fatbin-unbounded" >"$W/unbounded-build.log" 2>&1
unbounded_build=$?
unbounded_rc=99
if [ $unbounded_build -eq 0 ]; then
	(ulimit -c 0; "$W/bad_fatbin-unbounded" lying-header) \
	    >"$W/unbounded.out" 2>"$W/unbounded.err"
	unbounded_rc=$?
fi
# The unbounded stub reads past the mapping and dies on the signal; it never
# reaches the refusal.  A bound that is only advisory is not a bound.
[ $unbounded_build -eq 0 ] && [ $unbounded_rc -ge 128 ]
expect_rc "mutant: a stub that trusts the header length reads out of bounds and dies" $? 0

# The stub must find the bound in the loaded object that holds the pointer,
# not in the container's own header.  A stub that reads the bound out of the
# header accepts the lying header; the real one refuses it.
grep -q 'bound = cnfatbin_bound(data);' "$CN/libcudart-stub/cudart_stub.c" &&
    ! grep -q 'bound = cnfatbin_bound(data);' \
        "$W/cn-unbounded/libcudart-stub/cudart_stub.c"
expect_rc "the stub takes its bound from the object, not from the header" $? 0

# A reader that accepts a container it must refuse must be caught.  Change the
# reader's own limit check without changing its call site: the old default
# branch accepts it, while the reader refuses it.
cp -R "$CN" "$W/cn-extra-header-error"
awk '
/if \(entries_count > CNFATBIN_MAX_ENTRIES\)/ {
	print
	getline
	sub(/return .*;/, "return CNFATBIN_OK;")
	print
	next
}
{ print }
' "$W/cn-extra-header-error/fatbin/cnfatbin_reader.c" \
    >"$W/cn-extra-header-error/cnfatbin_reader.c.new" &&
    mv "$W/cn-extra-header-error/cnfatbin_reader.c.new" \
    "$W/cn-extra-header-error/fatbin/cnfatbin_reader.c"
sh "$W/cn-extra-header-error/mksdk.sh" "$W/sdk-extra-header-error" \
    >"$W/extra-header-error-mksdk.log" 2>&1
build_rc=$?
if [ $build_rc -eq 0 ]; then
	"$LLVM/bin/clang" -std=c11 -Wall -Wextra -Werror -I"$CN/fatbin" \
	    "$W/bad_fatbin.c" \
	    -L"$W/sdk-extra-header-error/lib64" \
	    -Wl,-rpath,"$W/sdk-extra-header-error/lib64" -lcudart \
	    -o "$W/bad_fatbin-extra-error" >"$W/extra-header-error-build.log" 2>&1
	build_rc=$?
fi
if [ $build_rc -eq 0 ]; then
	"$W/bad_fatbin-extra-error" too-many-members \
	    >"$W/extra-header-error.out" 2>"$W/extra-header-error.err"
	rc=$?
else
	rc=99
fi
# The mutant accepts the container, so the case no longer refuses it.
[ $build_rc -eq 0 ] && [ $rc -ne 0 ] && [ ! -s "$W/extra-header-error.err" ]
expect_rc "mutant: a reader that accepts too many entries is caught" $? 0
# The two limits have distinct reasons in the machine-readable refusal too.
# Time: O(two traces).  Space: O(one trace).
for case_name in too-many-members oversized-header; do
	case $case_name in
	too-many-members) expected_reason='too many entries in the container' ;;
	oversized-header) expected_reason='cuda-native fatbin is larger than the limit' ;;
	esac
	CUDA_NATIVE_STUB_TRACE=1 "$W/bad_fatbin" "$case_name" \
	    >"$W/$case_name-trace.out" 2>"$W/$case_name-trace.err"
	rc=$?
	[ $rc -eq 0 ] && grep -Fq "\"reason\":\"$expected_reason\"" "$W/$case_name-trace.err"
	expect_rc "$case_name refusal trace names its specific limit" $? 0
done
CUDA_NATIVE_STUB_TRACE=1 "$W/bad_fatbin" bad-data >"$W/refused-trace.out" 2>"$W/refused-trace.err"
rc=$?
grep '^{' "$W/refused-trace.err" >"$W/refused-trace.jsonl"
[ $rc -eq 0 ] && grep -q '^libcudart-stub: ' "$W/refused-trace.err" &&
    python3 -I - "$W/refused-trace.jsonl" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
assert len(records) == 4
assert records[0]["event"] == "register_fatbin"
assert records[0]["refused"] is True and records[0]["reason"]
assert "members" not in records[0]
assert records[1]["event"] == "register_function" and records[1]["handle"] is None
assert records[1]["name"] == "orphan"
assert records[2] == {"event": "register_fatbin_end", "handle": None}
assert records[3] == {"event": "unregister_fatbin", "handle": None}
PY
expect_rc "a refused fatbin and its later NULL-handle calls have distinct trace records" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/refused-trace.jsonl" \
    >"$W/refused-trace.schema" 2>&1
expect_rc "refused and NULL-handle runtime records validate against the trace schema" $? 0
