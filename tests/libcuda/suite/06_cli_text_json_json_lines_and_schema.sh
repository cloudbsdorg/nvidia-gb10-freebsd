#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 6 of 14: CLI text, JSON, JSON Lines and schema
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- CLI text, JSON, JSON Lines and schema --------------------------------
run_case "text output on the default fake device" env CUDA_NATIVE_BACKEND=fake "$INFO"
env CUDA_NATIVE_BACKEND=fake "$INFO" >"$W/text.out" 2>"$W/text.err"
rc=$?
expect_rc "text mode exit status" "$rc" 0
grep -q '^cuda_version 13.0 (13, 0, 0)$' "$W/text.out" &&
    grep -q '^cuda_native_version 0.1.0 (0, 1, 0)$' "$W/text.out" &&
    grep -q '^  name cuda-native fake GB206$' "$W/text.out" &&
    grep -q '^  total_memory_bytes 17179869184$' "$W/text.out" &&
    grep -q '^  multiprocessor_count 36$' "$W/text.out" && [ ! -s "$W/text.err" ]
rc=$?
expect_rc "text output contains versions, identity, memory and SM count" "$rc" 0

VAL="python3 -I $SRC/tests/libnvrm/schema_validate.py $SCHEMA"
for profile in gb206 gb206,gb10; do
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=$profile "$INFO" --json >"$W/$profile.json"
	rc=$?
	expect_rc "--json exits 0 for $profile" "$rc" 0
	$VAL "$W/$profile.json"
	rc=$?
	expect_rc "--json validates for $profile" "$rc" 0
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=$profile "$INFO" --jsonl >"$W/$profile.jsonl"
	rc=$?
	expect_rc "--jsonl exits 0 for $profile" "$rc" 0
	$VAL "$W/$profile.jsonl"
	rc=$?
	expect_rc "--jsonl validates each record for $profile" "$rc" 0
done
[ "$(wc -l <"$W/gb206,gb10.json" | tr -d ' ')" = 1 ]
rc=$?
expect_rc "--json is exactly one line" "$rc" 0
[ "$(wc -l <"$W/gb206,gb10.jsonl" | tr -d ' ')" = 4 ]
rc=$?
expect_rc "two-device --jsonl is header + 2 devices + end" "$rc" 0
python3 -I - "$W/gb206.json" "$W/gb206,gb10.json" "$W/gb206,gb10.jsonl" <<'PY'
import json, sys
one = json.load(open(sys.argv[1]))
two = json.load(open(sys.argv[2]))
stream = [json.loads(line) for line in open(sys.argv[3])]
assert one["cuda_version"] == {"string":"13.0", "major":13, "minor":0, "patch":0}
assert one["cuda_native_version"] == {"string":"0.1.0", "major":0, "minor":1, "patch":0}
a = one["devices"][0]
assert a["uuid"] == "GPU-cb14a000-0000-4000-8000-000000000001"
assert a["total_memory_bytes"] == 16 * 1024**3
assert a["attributes"]["compute_capability_major"] == 12
assert a["attributes"]["compute_capability_minor"] == 0
assert a["attributes"]["multiprocessor_count"] == 36
assert a["attributes"]["integrated"] == 0
assert a["attributes"]["max_threads_per_block"] == 1024
assert a["attributes"]["max_shared_memory_per_block"] == 48 * 1024
assert a["attributes"]["max_shared_memory_per_block_optin"] == 99 * 1024
assert a["attributes"]["warp_size"] == 32
assert a["attributes"]["virtual_memory_management_supported"] == 1
assert a["attributes"]["cooperative_launch"] == 0
b = two["devices"][1]
assert b["name"] == "cuda-native fake GB10"
assert b["uuid"] == "GPU-cb14a000-0000-4000-8000-000000000002"
assert b["total_memory_bytes"] == 128 * 1024**3
assert b["attributes"]["compute_capability_minor"] == 1
assert b["attributes"]["multiprocessor_count"] == 48
assert b["attributes"]["integrated"] == 1
assert b["attributes"]["pci_domain_id"] == 15
assert two["device_count"] == len(two["devices"]) == 2
assert [d["ordinal"] for d in two["devices"]] == [0, 1]
assert [r["kind"] for r in stream] == ["header", "device", "device", "end"]
assert stream[0]["device_count"] == stream[-1]["count"] == 2
PY
rc=$?
expect_rc "JSON semantics: all synthetic values, versions and stream counts" "$rc" 0

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$INFO" --json >"$W/unsupported-attribute.json" 2>"$W/unsupported-attribute.err"
rc=$?
expect_rc "an unsupported attribute does not abort --json" "$rc" 0
$VAL "$W/unsupported-attribute.json"
rc=$?
expect_rc "JSON null for an unsupported attribute validates" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$INFO" --jsonl >"$W/unsupported-attribute.jsonl" 2>>"$W/unsupported-attribute.err"
rc=$?
expect_rc "an unsupported attribute does not abort --jsonl" "$rc" 0
$VAL "$W/unsupported-attribute.jsonl"
rc=$?
expect_rc "JSON Lines null for an unsupported attribute validates" "$rc" 0
python3 -I - "$W/unsupported-attribute.json" "$W/unsupported-attribute.jsonl" <<'PY'
import json, sys
document = json.load(open(sys.argv[1]))
stream = [json.loads(line) for line in open(sys.argv[2])]
assert document["devices"][0]["attributes"]["cooperative_launch"] is None
assert stream[1]["attributes"]["cooperative_launch"] is None
assert document["devices"][0]["attributes"]["warp_size"] == 32
PY
rc=$?
expect_rc "unsupported attributes stay present as null" "$rc" 0

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=utf8 "$INFO" --json \
    >"$W/utf8.json" 2>"$W/utf8.err"
rc=$?
expect_rc "UTF-8 fake profile produces JSON" "$rc" 0
python3 -I - "$W/utf8.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
document = json.loads(raw)
expected = "cuda-native fake \u2122 \u00e9 \ufffd \x01\x7f"
assert document["devices"][0]["name"] == expected, repr(document["devices"][0]["name"])
assert "\u2122".encode("utf-8") in raw
assert "\u00e9".encode("utf-8") in raw
assert b"\\ufffd" in raw
assert b"\\u0001" in raw and b"\\u007f" in raw
PY
rc=$?
expect_rc "JSON preserves UTF-8, replaces invalid bytes and escapes controls" "$rc" 0

# Every code point the library refuses to copy through is escaped: the raw
# bytes are absent and the escape is present.  One case per code point, in
# the text diagnostic and in the JSON document.  The list of code points is
# the list of the table of the production code: the program below compiles
# that header in and prints its code points, so a code point that is added
# to the table is added to the test with it and the test keeps no copy of
# it.
cc $CFLAGS -I"$L" "$T/control_points.c" -o "$W/bin/control_points" \
    >"$W/build-control-points.log" 2>&1
rc=$?
expect_rc "the program of the table of the control code points compiles" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-control-points.log"
[ -x "$W/bin/control_points" ]
rc=$?
expect_rc "the program of the table of the control code points is there" "$rc" 0
control_points() {	# control_points; one code point per line, in hex
	"$W/bin/control_points"
}
control_ranges() {	# control_ranges; one range per line, first:last, in hex
	"$W/bin/control_points" ranges
}
# The UTF-8 bytes of a code point as the octal escapes of printf: the shell
# of the test has no \u in its printf.
utf8_escapes() {	# utf8_escapes CODEPOINT
	_n=$((0x$1))
	if [ "$_n" -lt 128 ]; then
		printf '\\%03o' "$_n"
	elif [ "$_n" -lt 2048 ]; then
		printf '\\%03o\\%03o' $((0xC0 | (_n >> 6))) \
		    $((0x80 | (_n & 0x3F)))
	elif [ "$_n" -lt 65536 ]; then
		printf '\\%03o\\%03o\\%03o' $((0xE0 | (_n >> 12))) \
		    $((0x80 | ((_n >> 6) & 0x3F))) $((0x80 | (_n & 0x3F)))
	else
		printf '\\%03o\\%03o\\%03o\\%03o' $((0xF0 | (_n >> 18))) \
		    $((0x80 | ((_n >> 12) & 0x3F))) \
		    $((0x80 | ((_n >> 6) & 0x3F))) $((0x80 | (_n & 0x3F)))
	fi
}
control_case() {	# control_case CODEPOINT
	_cp=$1
	_raw=$(printf "x$(utf8_escapes "$_cp")y")
	env CUDA_NATIVE_BACKEND="$_raw" "$INFO" \
	    >"$W/control.out" 2>"$W/control.err"
	rc=$?
	if [ "$rc" -eq 1 ]; then
		ok "the control code point U+$_cp is refused"
	else
		bad "the control code point U+$_cp is refused (rc=$rc)"
	fi
	if grep -qF "\\u$_cp" "$W/control.err"; then
		ok "the text diagnostic escapes U+$_cp"
	else
		bad "the text diagnostic escapes U+$_cp"
	fi
	case $_cp in
	0009|000a|000d)
		# A white space control is in the output itself, so only the
		# escape can be checked.
		;;
	*)
		if grep -qF "$_raw" "$W/control.err"; then
			bad "the text diagnostic holds no raw U+$_cp"
		else
			ok "the text diagnostic holds no raw U+$_cp"
		fi
		;;
	esac
	env CUDA_NATIVE_BACKEND="$_raw" "$INFO" --json \
	    >"$W/control.json" 2>"$W/control-json.err"
	rc=$?
	if [ "$rc" -eq 1 ] && grep -qF "\\u$_cp" "$W/control.json"; then
		ok "the JSON document escapes U+$_cp"
	else
		bad "the JSON document escapes U+$_cp (rc=$rc)"
	fi
}
profile_control_case() {	# profile_control_case CODEPOINT
	_cp=$1
	_raw=$(printf "gb$(utf8_escapes "$_cp")")
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_raw" "$INFO" \
	    >"$W/profile-control.out" 2>"$W/profile-control.err"
	rc=$?
	if [ "$rc" -eq 1 ] && grep -qF "\\u$_cp" "$W/profile-control.err"; then
		ok "the profile diagnostic escapes U+$_cp"
	else
		bad "the profile diagnostic escapes U+$_cp (rc=$rc)"
	fi
}
for cp in $(control_points); do
	control_case "$cp"
done
# The controls that a reader cannot see are the ones checked in the profile
# diagnostic too: every code point of the table that is not an ASCII one.
# The list starts at the first code point above the ASCII block, so the C1
# controls are in it: a code point that is not ASCII is a code point a
# reader cannot see.
# The comparison is numeric: a code point of a supplementary plane sorts
# before U+0080 as a string, so a string comparison would leave it out.
profile_points=$(control_points | python3 -I -c '
import sys
for line in sys.stdin:
    code = int(line.strip(), 16)
    if code > 0x7f:
        sys.stdout.write("%04x\n" % code)
')
for cp in $profile_points; do
	profile_control_case "$cp"
done
# The block of the controls above the ASCII one is the first range of the
# table that reaches above it.  Its ends and its middle come from the
# table: the test names no code point of the table.
block=$(control_ranges | python3 -I -c '
import sys
for line in sys.stdin:
    first, last = line.strip().split(":")
    if int(last, 16) > 0x7f:
        sys.stdout.write("%s %s\n" % (first, last))
        break
')
block_first=$(printf '%s\n' "$block" | cut -d' ' -f1)
block_last=$(printf '%s\n' "$block" | cut -d' ' -f2)
[ -n "$block_first" ] && [ -n "$block_last" ]
rc=$?
expect_rc "the table holds a block of controls above the ASCII one" "$rc" 0
# The ends of the block that the profile cases must hold: the last code
# point of the block and the first one of it that is not ASCII.  They come
# from the list of the profile cases, so a block that starts in the ASCII
# range does not break the check.
block_ends=$(printf '%s\n' "$profile_points" | python3 -I -c '
import sys
first, last = int(sys.argv[1], 16), int(sys.argv[2], 16)
codes = [int(line, 16) for line in sys.stdin]
inside = [code for code in codes if first <= code <= last]
assert inside, "the block holds no code point above the ASCII one"
sys.stdout.write("%04x %04x\n" % (min(inside), max(inside)))
' "$block_first" "$block_last")
rc=$?
expect_rc "the ends of the block of controls above the ASCII one are found" \
    "$rc" 0
block_first=$(printf '%s\n' "$block_ends" | cut -d' ' -f1)
block_last=$(printf '%s\n' "$block_ends" | cut -d' ' -f2)
block_middle=$(python3 -I -c 'import sys
print("%04x" % ((int(sys.argv[1], 16) + int(sys.argv[2], 16)) // 2))' \
    "$block_first" "$block_last")
# The block is in the list of the profile cases: its first code point above
# the ASCII one and its last one.
for cp in "$block_first" "$block_last"; do
	if printf '%s\n' "$profile_points" | grep -qx "$cp"; then
		ok "the profile cases hold the control U+$cp of the block above ASCII"
	else
		bad "the profile cases hold the control U+$cp of the block above ASCII"
	fi
done
# A control of the middle of the block is checked by name, so a range that
# loses its middle is caught even when its ends are still there.
profile_control_case "$block_middle"
# The profile diagnostic wraps the bad value in the delimiter it escapes: a
# value that holds a quote cannot close the value and hide what follows it.
# The delimiter is the double quote, the one the escaping helper escapes, so
# the value that is tested holds a double quote and not another one.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE='a"b' "$INFO" \
    >"$W/quote-profile.out" 2>"$W/quote-profile.err"
rc=$?
expect_rc "a profile with the delimiter in it is refused" "$rc" 1
python3 -I - "$W/quote-profile.err" <<'PY'
import sys
text = open(sys.argv[1], errors="replace").read()
assert 'unknown profile "a\\"b"' in text, text
assert 'unknown profile "a"b"' not in text, text
PY
rc=$?
expect_rc "the profile diagnostic escapes the quote it uses as a delimiter" "$rc" 0
# A quote that is not the delimiter is an ordinary character: it is copied
# through, inside the delimited value.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="a'b" "$INFO" \
    >"$W/apostrophe-profile.out" 2>"$W/apostrophe-profile.err"
rc=$?
expect_rc "a profile with an apostrophe in it is refused" "$rc" 1
python3 -I - "$W/apostrophe-profile.err" <<'PY'
import sys
text = open(sys.argv[1], errors="replace").read()
assert 'unknown profile "a\'b"' in text, text
PY
rc=$?
expect_rc "the profile diagnostic keeps the quote that is not its delimiter" "$rc" 0

# A changed library default must change the CLI's reported backend too.
DB=$W/default-backend
mkdir -p "$DB"
cp "$L/cuda_backend.c" "$DB/cuda_backend.c"
sed -i '' 's/default_backend = "nvrm"/default_backend = "fake"/' \
    "$DB/cuda_backend.c"
! cmp -s "$DB/cuda_backend.c" "$L/cuda_backend.c"
rc=$?
expect_rc "the shared backend-default mutant changed the library default" "$rc" 0
(
    # Every source of the library but the backend file, which the mutant
    # replaces: the list is the SRCS of the Makefile, so the test and the
    # real build cannot name different files and a split adds no line here.
    set --
    for _src in $(cd "$L" && make -V SRCS); do
        [ "$_src" = cuda_backend.c ] && continue
        if [ -f "$L/$_src" ]; then
            set -- "$@" "$L/$_src"
        else
            set -- "$@" "$L/test/fixtures/$_src"
        fi
    done
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$L" -I"$SDK" \
        "$@" "$DB/cuda_backend.c" -lthr -o "$DB/libcuda.so.1" &&
    ln -s libcuda.so.1 "$DB/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$DB" -lcuda -lthr -o "$DB/cuda-native-info"
) >"$DB/build.log" 2>&1
rc=$?
expect_rc "shared backend-default mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env -u CUDA_NATIVE_BACKEND LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" \
	    --json >"$DB/output.json" 2>"$DB/error.log"
	rc=$?
	expect_rc "patched fake default produces a device report" "$rc" 0
	python3 -I - "$DB/output.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["backend"] == "fake", d["backend"]
assert d["device_count"] == 1
assert d["devices"][0]["name"] == "cuda-native fake GB206"
PY
	rc=$?
	expect_rc "CLI backend follows the patched library default" "$rc" 0
	env -u CUDA_NATIVE_BACKEND LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" \
	    --help >"$DB/help.out" 2>&1
	grep -q "(default $library_synthetic)" "$DB/help.out" &&
	    ! grep -q "(default $library_native)" "$DB/help.out"
	rc=$?
	expect_rc "--help follows the patched library default backend" "$rc" 0
	env -u CUDA_NATIVE_BACKEND CUDA_NATIVE_FAKE_PROFILE=gb100 \
	    LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" >"$DB/bad-profile.out" \
	    2>"$DB/bad-profile.err"
	rc=$?
	expect_rc "CLI validates profiles against a patched fake default" "$rc" 1
	grep -q 'CUDA_NATIVE_FAKE_PROFILE: unknown profile "gb100"' \
	    "$DB/bad-profile.err"
	rc=$?
	expect_rc "patched fake default retains the named profile diagnostic" "$rc" 0
fi

# A provider profile added to the library must be known to an existing CLI.
PT=$W/profile-table
mkdir -p "$PT"
libcuda_copy "$PT"/ && cp "$L"/*.h "$PT"/
python3 -I - "$PT/cuda_fake_profiles.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
start = text.index('\t{\n\t\t.profile = "gb206",')
end = text.index('\n\t},', start) + len('\n\t},')
entry = text[start:end]
entry = entry.replace('"gb206"', '"gb202"').replace(
    '"cuda-native fake GB206"', '"cuda-native fake GB202"')
entry = entry.replace('0x00, 0x00, 0x00, 0x01 }',
    '0x00, 0x00, 0x00, 0x04 }')
assert entry != text[start:end]
open(path, "w").write(text[:start] + entry + '\n' + text[start:])
PY
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -DCUDA_NATIVE_TESTING \
        -I"$O/lib" -I"$PT" -I"$SDK" "$PT"/*.c -lthr -o "$PT/libcuda.so.1" &&
    ln -s libcuda.so.1 "$PT/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$PT" -lcuda -lthr -o "$PT/cuda-native-info"
) >"$PT/build.log" 2>&1
rc=$?
expect_rc "added-profile library and unmodified CLI build" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,80p' "$PT/build.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb202 \
	    LD_LIBRARY_PATH="$PT" "$PT/cuda-native-info" --json \
	    >"$PT/output.json" 2>"$PT/error.log"
	rc=$?
	expect_rc "CLI accepts a profile known only to the library table" "$rc" 0
	if [ -s "$PT/output.json" ]; then
		python3 -I - "$PT/output.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB202"
PY
		rc=$?
	else
		rc=1
	fi
	expect_rc "added profile reaches the CLI device report" "$rc" 0
	env LD_LIBRARY_PATH="$PT" "$PT/cuda-native-info" --help >"$PT/help.out" 2>&1
	grep -q 'gb202' "$PT/help.out" &&
	    ! grep -q '^  gb206,gb10 (default gb206)\.$' "$PT/help.out"
	rc=$?
	expect_rc "--help names the profile the library added" "$rc" 0
fi

# A provider renamed in the library must still take the fake profiles: the CLI
# asks the library which provider takes them, it does not know the names.
# Both providers are renamed here, so a tool that carries a provider name of
# its own names one that does not exist.
SP=$W/provider-mutant
mkdir -p "$SP"
libcuda_copy "$SP/" && cp "$L"/*.h "$SP/"
sed -i '' 's/\.backend = "fake"/.backend = "synthetic"/' "$SP/cuda_fake.c"
sed -i '' 's/\.backend = "nvrm"/.backend = "native"/' "$SP/cuda_nvrm.c"
sed -i '' 's/default_backend = "nvrm"/default_backend = "native"/' \
    "$SP/cuda_backend.c"
grep -q '\.backend = "synthetic"' "$SP/cuda_fake.c" &&
    grep -q '\.backend = "native"' "$SP/cuda_nvrm.c" &&
    grep -q 'default_backend = "native"' "$SP/cuda_backend.c"
rc=$?
expect_rc "the renamed provider mutant changed the library" "$rc" 0
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$SP" -I"$SDK" \
        "$SP"/*.c -lthr -o "$SP/libcuda.so.1" &&
    ln -s libcuda.so.1 "$SP/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$SP" -lcuda -lthr -o "$SP/cuda-native-info" &&
    cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$SP" -I"$SDK" -I"$T" \
        "$T"/api_test*.c "$T/t_counters.c" "$SP"/*.c -lthr -o "$SP/api_test"
) >"$SP/build.log" 2>&1
rc=$?
expect_rc "the renamed provider library and the unmodified CLI build" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,80p' "$SP/build.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=synthetic CUDA_NATIVE_FAKE_PROFILE=gb100 \
	    LD_LIBRARY_PATH="$SP" "$SP/cuda-native-info" >"$SP/output.txt" \
	    2>"$SP/error.txt"
	rc=$?
	expect_rc "a renamed provider still gives the named-profile diagnostic" "$rc" 1
	grep -q 'CUDA_NATIVE_FAKE_PROFILE: unknown profile "gb100"' "$SP/error.txt"
	rc=$?
	expect_rc "the renamed provider reaches the named-profile diagnostic" "$rc" 0
	# The provider that takes the profiles applies them: the reported
	# device follows the profile that was asked for.
	env CUDA_NATIVE_BACKEND=synthetic CUDA_NATIVE_FAKE_PROFILE=gb10 \
	    LD_LIBRARY_PATH="$SP" "$SP/cuda-native-info" --json \
	    >"$SP/profile.json" 2>"$SP/profile.err"
	rc=$?
	expect_rc "a renamed provider applies a valid profile" "$rc" 0
	python3 -I - "$SP/profile.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
	rc=$?
	expect_rc "the reported device follows the selected profile" "$rc" 0
	# The advice for the provider that cannot be used comes from the
	# library, so it names the providers the library knows.
	"$SP/api_test" providers >"$SP/providers.out" 2>&1
	rc=$?
	expect_rc "the renamed library reports its provider names" "$rc" 0
	mutant_hint=$(sed -n 's/^hint //p' "$SP/providers.out")
	mutant_synthetic=$(sed -n 's/^synthetic //p' "$SP/providers.out")
	[ -n "$mutant_hint" ] && [ "$mutant_synthetic" = synthetic ]
	rc=$?
	expect_rc "the renamed library advises its own provider names" "$rc" 0
	env CUDA_NATIVE_BACKEND=native LD_LIBRARY_PATH="$SP" \
	    "$SP/cuda-native-info" >"$SP/native.out" 2>"$SP/native.err"
	rc=$?
	expect_rc "the renamed native provider fails as the stub does" "$rc" 1
	grep -q -F "$mutant_hint" "$SP/native.err"
	rc=$?
	expect_rc "the unsupported-provider advice comes from the library" "$rc" 0
fi

# The capability the library reports and the behavior of the provider are
# one fact: a provider that the library says takes the fake profiles applies
# them, so the reported device follows the selected profile.
env CUDA_NATIVE_BACKEND="$library_synthetic" CUDA_NATIVE_FAKE_PROFILE=gb10 \
    "$INFO" --json >"$W/capability.json" 2>"$W/capability.err"
rc=$?
expect_rc "a provider that takes the fake profiles applies them" "$rc" 0
python3 -I - "$W/capability.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
rc=$?
expect_rc "the reported device follows the selected profile" "$rc" 0
# A registry that does not apply the selection leaves the provider with its
# own default, while the library still reports that the provider takes the
# profiles: the mutant must be killed, and a build that fails must be a
# failure and not a skipped check.
PI=$W/profile-ignored-mutant
mkdir -p "$PI"
libcuda_copy "$PI/" && cp "$L"/*.h "$PI/"
sed -i '' 's/registry\.provider->kind == CUDA_PROVIDER_SYNTHETIC/registry.provider->kind != CUDA_PROVIDER_SYNTHETIC/' \
    "$PI/cuda_registry_device.c"
grep -q 'registry.provider->kind != CUDA_PROVIDER_SYNTHETIC' \
    "$PI/cuda_registry_device.c"
rc=$?
expect_rc "the profile-ignoring mutant changed the library" "$rc" 0
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$PI" -I"$SDK" \
        "$PI"/*.c -lthr -o "$PI/libcuda.so.1" &&
    ln -s libcuda.so.1 "$PI/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$PI" -lcuda -lthr -o "$PI/cuda-native-info"
) >"$PI/build.log" 2>&1
rc=$?
expect_rc "the profile-ignoring library and the unmodified CLI build" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb10 \
	    LD_LIBRARY_PATH="$PI" "$PI/cuda-native-info" --json \
	    >"$PI/profile.json" 2>"$PI/profile.err"
	python3 -I - "$PI/profile.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
	rc=$?
	if [ "$rc" -ne 0 ]; then
		ok "mutant killed by assertions: a provider that ignores the fake profiles"
	else
		bad "mutant SURVIVED: a provider that ignores the fake profiles"
	fi
else
	bad "the profile-ignoring mutant was not exercised: the build failed"
	sed -n '1,40p' "$PI/build.log"
fi

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 \
    "$INFO" --json >"$W/reordered.json"
python3 -I - "$W/reordered.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert [x["name"] for x in d["devices"]] == ["cuda-native fake GB10", "cuda-native fake GB206"]
PY
rc=$?
expect_rc "CLI observes visibility reordering" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES= \
    "$INFO" --json >"$W/empty.json"
rc=$?
expect_rc "empty visibility is a successful JSON result" "$rc" 0
$VAL "$W/empty.json"
rc=$?
expect_rc "empty device document validates" "$rc" 0
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["device_count"] == 0 and d["devices"] == []' "$W/empty.json"
rc=$?
expect_rc "empty device document has count zero and devices []" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$INFO" --jsonl >"$W/empty.jsonl"
[ "$(wc -l <"$W/empty.jsonl" | tr -d ' ')" = 2 ]
rc=$?
expect_rc "empty JSON Lines output is header + end" "$rc" 0
$VAL "$W/empty.jsonl"
rc=$?
expect_rc "empty JSON Lines output validates" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$INFO" >"$W/empty.txt"
grep -q '^no CUDA devices are visible (filtered by CUDA_VISIBLE_DEVICES=""; see libcuda(3))$' \
    "$W/empty.txt"
rc=$?
expect_rc "filtered-empty text output names CUDA_VISIBLE_DEVICES" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=0,999,1 "$INFO" >"$W/truncated-visibility.txt"
rc=$?
expect_rc "partially visible text report succeeds" "$rc" 0
grep -q '^device_count 1$' "$W/truncated-visibility.txt" &&
    grep -q '^visibility_filter "0,999,1"$' "$W/truncated-visibility.txt"
rc=$?
expect_rc "text report shows the visibility filter before a partial result" "$rc" 0

# A visibility value with a quote, a backslash, a newline and an escape must
# not break the report, and no control byte may reach the terminal.
evil_vis=$(printf '0,"\\\n\033')
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES="$evil_vis" "$INFO" >"$W/escaped.txt" 2>"$W/escaped.err"
rc=$?
expect_rc "a visibility value with control bytes still reports" "$rc" 0
[ "$(grep -c '^visibility_filter ' "$W/escaped.txt")" = 1 ]
rc=$?
expect_rc "the escaped visibility filter is exactly one report line" "$rc" 0
grep -q -F 'visibility_filter "0,\"\\\u000a\u001b"' "$W/escaped.txt"
rc=$?
expect_rc "the visibility filter escapes quotes, backslashes and control bytes" "$rc" 0
if grep -q "$(printf '\033')" "$W/escaped.txt"; then
	bad "no escape byte reaches the text report"
else
	ok "no escape byte reaches the text report"
fi
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES="$evil_vis" "$INFO" --json >"$W/escaped.json"
rc=$?
expect_rc "the JSON document is written for a visibility value with control bytes" "$rc" 0
python3 -I - "$W/escaped.json" "$evil_vis" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["visibility_filter"] == sys.argv[2], repr(d["visibility_filter"])
PY
rc=$?
expect_rc "the JSON document carries the same escaped visibility filter" "$rc" 0

env CUDA_NATIVE_BACKEND=nvrm "$INFO" --schema >"$W/schema.out"
rc=$?
expect_rc "--schema does not need a working provider" "$rc" 0
cmp -s "$W/schema.out" "$SCHEMA"
rc=$?
expect_rc "--schema is byte-identical to the committed schema" "$rc" 0
python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' "$SCHEMA"
rc=$?
expect_rc "the committed schema parses as JSON" "$rc" 0
for backend in not-a-provider "$library_native"; do
	env CUDA_NATIVE_BACKEND=$backend "$INFO" --json >"$W/error-$backend.json"
	rc=$?
	expect_rc "provider failure $backend returns 1" "$rc" 1
	$VAL "$W/error-$backend.json"
	rc=$?
	expect_rc "provider failure $backend is a schema-valid error" "$rc" 0
done
python3 -I - "$W/error-not-a-provider.json" "$W/error-$library_native.json" \
    "$library_native" "$library_hint" <<'PY'
import json, sys
da = json.load(open(sys.argv[1]))
db = json.load(open(sys.argv[2]))
native = sys.argv[3]
hint = sys.argv[4]
a = da["error"]
b = db["error"]
assert a["code"] == 1 and a["name"] == "CUDA_ERROR_INVALID_VALUE"
assert b["code"] == 801 and b["name"] == "CUDA_ERROR_NOT_SUPPORTED"
assert da["backend"] == "not-a-provider" and db["backend"] == native
assert hint in b["hint"], (hint, b.get("hint"))
PY
rc=$?
expect_rc "JSON errors carry codes, names, backend and the library's advice" "$rc" 0
env CUDA_NATIVE_BACKEND="$library_native" "$INFO" >"$W/nvrm.out" 2>"$W/nvrm.err"
rc=$?
expect_rc "text provider failure returns 1" "$rc" 1
grep -q 'CUDA_ERROR_NOT_SUPPORTED' "$W/nvrm.err"
rc=$?
expect_rc "text provider failure explains the error on stderr" "$rc" 0
grep -q "^cuda-native-info: $library_native provider: CUDA_ERROR_NOT_SUPPORTED:" \
    "$W/nvrm.err" && grep -q -F "$library_hint" "$W/nvrm.err"
rc=$?
expect_rc "text provider failure names the backend and the library's advice" "$rc" 0
env CUDA_NATIVE_BACKEND=not-a-provider "$INFO" >"$W/bad-backend.out" 2>"$W/bad-backend.err"
rc=$?
expect_rc "an invalid provider environment value returns 1" "$rc" 1
grep -q "^cuda-native-info: CUDA_NATIVE_BACKEND=not-a-provider is not a provider; use one of: $library_providers$" \
    "$W/bad-backend.err"
rc=$?
expect_rc "provider diagnostics name the variable and the library's providers" "$rc" 0
# A control byte in an environment value must not reach the terminal: the
# diagnostic carries the escaped form of the value.
evil_backend=$(printf 'x\033y')
env CUDA_NATIVE_BACKEND="$evil_backend" "$INFO" >"$W/evil-backend.out" \
    2>"$W/evil-backend.err"
rc=$?
expect_rc "an unknown provider with a control byte returns 1" "$rc" 1
grep -q "$(printf '\033')" "$W/evil-backend.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "no escape byte reaches the unknown-provider diagnostic"
else
	ok "no escape byte reaches the unknown-provider diagnostic"
fi
grep -q -F 'x\u001by' "$W/evil-backend.err"
rc=$?
expect_rc "the unknown-provider diagnostic carries the escaped value" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb100 "$INFO" \
    >"$W/bad-profile.out" 2>"$W/bad-profile.err"
rc=$?
expect_rc "an unknown fake profile environment value returns 1" "$rc" 1
grep -q "CUDA_NATIVE_FAKE_PROFILE: unknown profile \"gb100\"; known profiles: $library_profiles; give one or several separated by commas" \
    "$W/bad-profile.err"
rc=$?
expect_rc "profile diagnostics name the variable, value and valid profiles" "$rc" 0
# The list the diagnostic prints is a value the variable accepts: it is
# printed without spaces, so a reader can copy it.
known_profiles=$(sed -n 's/.*known profiles: \([^;]*\); give one or several.*/\1/p' \
    "$W/bad-profile.err")
[ -n "$known_profiles" ]
rc=$?
expect_rc "the unknown-profile diagnostic prints the known profiles" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$known_profiles" "$INFO" \
    >"$W/known-profiles.out" 2>"$W/known-profiles.err"
rc=$?
expect_rc "the printed profile list is accepted by the parser" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$(printf 'gb\033[2J')" \
    "$INFO" >"$W/evil-profile.out" 2>"$W/evil-profile.err"
rc=$?
expect_rc "an unknown profile with a control byte returns 1" "$rc" 1
grep -q "$(printf '\033')" "$W/evil-profile.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "no escape byte reaches the unknown-profile diagnostic"
else
	ok "no escape byte reaches the unknown-profile diagnostic"
fi
grep -q -F 'unknown profile "gb\u001b[2J"' "$W/evil-profile.err"
rc=$?
expect_rc "the unknown-profile diagnostic carries the escaped value" "$rc" 0
# A C1 control in its UTF-8 encoding is a control sequence in a terminal
# that implements 8-bit controls: it must not reach the terminal.
c1=$(printf '\302\233')
env CUDA_NATIVE_BACKEND="$c1" "$INFO" >"$W/c1-backend.out" \
    2>"$W/c1-backend.err"
rc=$?
expect_rc "an unknown provider with a C1 control returns 1" "$rc" 1
if grep -q "$(printf '\302\233')" "$W/c1-backend.err"; then
	bad "no C1 control reaches the unknown-provider diagnostic"
else
	ok "no C1 control reaches the unknown-provider diagnostic"
fi
grep -q -F 'CUDA_NATIVE_BACKEND=\u009b' "$W/c1-backend.err"
rc=$?
expect_rc "the unknown-provider diagnostic carries the escaped C1 control" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="gb$c1" "$INFO" \
    >"$W/c1-profile.out" 2>"$W/c1-profile.err"
rc=$?
expect_rc "an unknown profile with a C1 control returns 1" "$rc" 1
if grep -q "$(printf '\302\233')" "$W/c1-profile.err"; then
	bad "no C1 control reaches the unknown-profile diagnostic"
else
	ok "no C1 control reaches the unknown-profile diagnostic"
fi
grep -q -F 'unknown profile "gb\u009b"' "$W/c1-profile.err"
rc=$?
expect_rc "the unknown-profile diagnostic carries the escaped C1 control" "$rc" 0
env CUDA_NATIVE_BACKEND="$c1" "$INFO" --json >"$W/c1-backend.json" \
    2>"$W/c1-backend-json.err"
rc=$?
expect_rc "a C1 control in the backend still produces a JSON document" "$rc" 1
python3 -I - "$W/c1-backend.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
assert b"\xc2\x9b" not in raw, "the raw C1 bytes reached the JSON document"
assert b"\\u009b" in raw, "the escaped C1 control is missing"
document = json.loads(raw)
assert "\\u009b" in document["error"]["message"], \
    document["error"]["message"]
PY
rc=$?
expect_rc "the JSON document carries the escaped C1 control and no raw byte" "$rc" 0
# The line and paragraph separators are not JSON-safe: they are written as
# text in the JSON document too.
sep=$(printf '\342\200\250')
env CUDA_NATIVE_BACKEND="$sep" "$INFO" --json >"$W/separator.json" \
    2>"$W/separator.err"
rc=$?
expect_rc "a separator in the backend still produces a JSON document" "$rc" 1
python3 -I - "$W/separator.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
assert b"\xe2\x80\xa8" not in raw, "the raw separator reached the JSON document"
assert b"\\u2028" in raw, "the escaped separator is missing"
json.loads(raw)
PY
rc=$?
expect_rc "the JSON document carries the escaped separator and no raw byte" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb100 "$INFO" --json \
    >"$W/error-bad-profile.json"
rc=$?
expect_rc "an invalid profile still produces a JSON error" "$rc" 1
$VAL "$W/error-bad-profile.json"
rc=$?
expect_rc "the invalid-profile JSON error validates" "$rc" 0
python3 -I - "$W/error-not-a-provider.json" "$W/error-bad-profile.json" \
    "$library_providers" "$library_profiles" <<'PY'
import json, sys
backend = json.load(open(sys.argv[1]))
profile = json.load(open(sys.argv[2]))
providers = sys.argv[3]
profiles = sys.argv[4]
assert "CUDA_NATIVE_BACKEND=not-a-provider" in backend["error"]["message"]
assert "use one of: " + providers in backend["error"]["message"]
assert 'unknown profile "gb100"' in profile["error"]["message"]
assert "known profiles: " + profiles in profile["error"]["message"]
PY
rc=$?
expect_rc "JSON environment diagnostics carry the same actionable messages" "$rc" 0

"$INFO" --help >"$W/help.out" 2>&1
rc=$?
expect_rc "--help exits 0" "$rc" 0
"$INFO" -h >"$W/help-short.out" 2>&1
rc=$?
expect_rc "-h exits 0" "$rc" 0
cmp -s "$W/help-short.out" "$W/help.out" &&
    grep -q -F -- '-h, --help' "$W/help.out"
rc=$?
expect_rc "-h matches --help and is advertised beside it" "$rc" 0
grep -q -- '--jsonl' "$W/help.out" && grep -q -- '--schema' "$W/help.out"
rc=$?
expect_rc "--help describes JSON Lines and schema modes" "$rc" 0
grep -q '^CUDA_NATIVE_FAKE_PROFILE takes a comma-separated list of fake profiles:$' \
    "$W/help.out" &&
    grep -q "^  $library_profiles (default $library_default_profile)\.$" \
    "$W/help.out"
rc=$?
expect_rc "--help names both fake profiles on a split line" "$rc" 0
help_profiles=$(sed -n 's/^  \([A-Za-z0-9,]*\) (default [^)]*)\.$/\1/p' "$W/help.out")
[ -n "$help_profiles" ]
rc=$?
expect_rc "--help prints the fake profile list as one copyable value" "$rc" 0
case $help_profiles in
*" "*) rc=1 ;;
*) rc=0 ;;
esac
expect_rc "the printed fake profile list has no separator whitespace" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$help_profiles" "$INFO" \
    >"$W/help-profiles.out" 2>&1
rc=$?
expect_rc "the profile list the help prints is accepted by the parser" "$rc" 0
if grep -nE 'gb206|gb10|fake or nvrm|"fake"|"nvrm"' \
    "$L/cuda-native-info/cuda-native-info.c" >"$W/cli-hardcoded.out"; then
	cat "$W/cli-hardcoded.out"
	bad "the CLI tool source holds no hard-coded backend or profile list"
else
	ok "the CLI tool source holds no hard-coded backend or profile list"
fi
grep -q 'comma-separated indices or GPU-<uuid> prefixes' "$W/help.out" &&
    grep -q 'stops at the first invalid entry (libcuda(3))' "$W/help.out" &&
    grep -q 'Repeated devices also stop parsing' "$W/help.out"
rc=$?
expect_rc "--help gives visibility syntax and truncation behavior" "$rc" 0
python3 -I - "$W/help.out" <<'PY'
import re, sys
columns = []
for line in open(sys.argv[1]):
    row = re.match(r"^  (-h, --help|--jsonl|--json|--schema)( +)(\S.*)$", line)
    if row is not None:
        columns.append(2 + len(row.group(1)) + len(row.group(2)))
assert len(columns) == 4, columns
assert len(set(columns)) == 1, columns
PY
rc=$?
expect_rc "every help option row starts its description in one column" "$rc" 0
# The provider list lives in the library.  The schema names the same values,
# and the help text is where the library reports them.
providers=$(sed -n 's/^CUDA_NATIVE_BACKEND selects a provider: \(.*\) (default .*)\.$/\1/p' \
    "$W/help.out")
[ -n "$providers" ]
rc=$?
expect_rc "the help names the provider list the library reports" "$rc" 0
python3 -I - "$SCHEMA" "$providers" <<'PY'
import json, sys
schema = json.load(open(sys.argv[1]))
names = [n.strip() for n in sys.argv[2].split(",") if n.strip()]
enums = []
def walk(node):
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "backend" and isinstance(value, dict) and "enum" in value:
                enums.append(value["enum"])
            walk(value)
    elif isinstance(node, list):
        for item in node:
            walk(item)
walk(schema)
assert enums, "the schema names no backend enum"
for enum in enums:
    assert enum == names, (enum, names)
PY
rc=$?
expect_rc "the schema backend enum is the provider list the library reports" "$rc" 0
awk 'length($0) > 79 {
	print "help line exceeds 79 columns: " $0
	failed = 1
}
END { exit failed }' "$W/help.out"
rc=$?
expect_rc "--help fits an 80-column terminal" "$rc" 0
"$INFO" --not-an-option >/dev/null 2>&1
rc=$?
expect_rc "unknown CLI option exits 2" "$rc" 2
"$INFO" extra >/dev/null 2>&1
rc=$?
expect_rc "positional CLI argument exits 2" "$rc" 2
"$INFO" --json --jsonl >/dev/null 2>"$W/modes.err"
rc=$?
expect_rc "multiple output modes exit 2" "$rc" 2
grep -q 'exclude each other' "$W/modes.err"
rc=$?
expect_rc "multiple output modes explain the conflict" "$rc" 0

