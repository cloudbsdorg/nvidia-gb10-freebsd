#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 9 of 14: the table of the control code points
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- the table of the control code points ---------------------------------
# The table of the code points that the tool escapes is the one of the
# production code: the test reads it and keeps no copy of it, so a code
# point that is added to the table is exercised with it.
# The check for a copy looks for the form a copy takes: a pair of code
# points of the table, written as the table writes them.  The pattern is
# written in one piece, so that it does not match itself.
copy_pattern='0x[0-9a-f]{4}, *0x[0-9a-f]{4}'
grep -E "$copy_pattern" $(suite_files "$SRC") \
    "$SRC/tests/libcuda/control_points.c" >"$W/table-copy.out" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then
	cat "$W/table-copy.out"
	bad "the test keeps no copy of the table of the control code points"
elif [ "$rc" -eq 1 ]; then
	ok "the test keeps no copy of the table of the control code points"
else
	cat "$W/table-copy.out"
	bad "the check for a copy of the table of the control code points failed"
fi
# The list follows the table: a range that is added to the table is added to
# the list of the code points the test exercises.  The copy of the table in
# the scratch directory is changed in two ways: the last range of the table
# is narrowed by one code point, and a range that the production table does
# not hold is written where the table is written.  The change finds the
# ranges by their shape and names no code point of the production table, so
# a table that changes does not break the change.
MT=$W/table-mutant
mkdir -p "$MT"
# The change is a program of its own: it is run on the table of the
# production code and on a table whose ranges are in another order, so the
# check knows that it narrows the range that ends highest and not the
# range that is written last.
cat >"$W/table-mutation.py" <<'PYEOF'
import re, sys
source, target, report = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(source).read()
# The ranges of the table, found by their shape.
ranges = list(re.finditer(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", text))
assert ranges, "the table of the control code points is not in the header"
# The range under test is the one that ends highest: the order of the
# ranges in the header is not the order of their ends.
final = max(ranges, key=lambda entry: int(entry.group(2), 16))
last = int(final.group(2), 16)
synthetic = last + 1
first = int(final.group(1), 16)
assert last > first, "the range that ends highest holds one code point"
narrowed = (text[:final.start()] + "{ 0x%04x, 0x%04x }" % (first, last - 1) +
    text[final.end():])
# The range that is added is written where the table is written: after the
# line that defines the macro of the table.
out = []
for line in narrowed.split("\n"):
    out.append(line)
    if line.startswith("#define CUDA_NATIVE_CONTROL_RANGES "):
        out.append("\t{ 0x%04x, 0x%04x },\t/* a range that is added */ \\"
            % (synthetic, synthetic))
open(target, "w").write("\n".join(out))
open(report, "w").write("%04x\n%04x\n" % (synthetic, last))
PYEOF
python3 -I "$W/table-mutation.py" "$L/control_ranges.h" \
    "$MT/control_ranges.h" "$W/table-mutation.txt"
rc=$?
expect_rc "the table of the control code points with an added range is written" "$rc" 0
synthetic=
dropped=
if [ "$rc" -eq 0 ]; then
	synthetic=$(sed -n '1p' "$W/table-mutation.txt")
	dropped=$(sed -n '2p' "$W/table-mutation.txt")
	cc $CFLAGS -I"$MT" -I"$L" "$T/control_points.c" \
	    -o "$W/bin/control_points-mutant" \
	    >"$W/build-control-points-mutant.log" 2>&1
	rc=$?
	expect_rc "the program of the changed table of the control code points compiles" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-control-points-mutant.log"
fi
if [ -x "$W/bin/control_points-mutant" ]; then
	if "$W/bin/control_points-mutant" | grep -qx "$synthetic"; then
		ok "the list of the code points follows the table of the production code"
	else
		bad "the list of the code points follows the table of the production code"
	fi
	if control_points | grep -qx "$synthetic"; then
		bad "the list of the code points holds a code point the table does not have"
	else
		ok "the list of the code points holds no code point the table does not have"
	fi
	# The changed table holds every code point of the table but the one
	# the change dropped, and it holds no other: a change that narrows
	# another range widens the table, and that is caught here.
	control_points >"$W/points-production.txt"
	python3 -I - "$W/points-production.txt" "$W/bin/control_points-mutant" \
	    "$dropped" "$synthetic" <<'PY'
import subprocess, sys
production = open(sys.argv[1]).read().split()
mutant = subprocess.run([sys.argv[2]], capture_output=True,
    text=True).stdout.split()
dropped, synthetic = sys.argv[3], sys.argv[4]
missing = [code for code in production if code not in set(mutant)]
extra = [code for code in mutant if code not in set(production)]
assert missing == [dropped], (missing, dropped)
assert extra == [synthetic], extra
PY
	rc=$?
	expect_rc "the changed table of the control code points lost one code point" \
	    "$rc" 0
	# The same change on a table whose ranges are in another order: the
	# change narrows the range that ends highest, and the table that
	# comes of it loses the same code point and nothing else.
	RO=$W/table-reordered
	RM=$W/table-reordered-mutant
	mkdir -p "$RO" "$RM"
	python3 -I - "$L/control_ranges.h" "$RO/control_ranges.h" <<'PY'
import re, sys
source, target = sys.argv[1], sys.argv[2]
text = open(source).read()
ranges = re.findall(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", text)
assert len(ranges) > 1, "the table of the control code points has no ranges"
# The ranges of the table in another order: the table does not depend on
# the order of its ranges.
body = []
for position, (first, last) in enumerate(reversed(ranges)):
    line = "\t{ 0x%s, 0x%s }" % (first, last)
    if position != len(ranges) - 1:
        line += ","
    if position != len(ranges) - 1:
        line += " \\"
    body.append(line)
open(target, "w").write("#define CUDA_NATIVE_CONTROL_RANGES \\\n" +
    "\n".join(body) + "\n")
PY
	rc=$?
	expect_rc "the table of the control code points in another order is written" \
	    "$rc" 0
	if [ "$rc" -eq 0 ]; then
		python3 -I "$W/table-mutation.py" "$RO/control_ranges.h" \
		    "$RM/control_ranges.h" "$W/table-mutation-reordered.txt"
		rc=$?
		expect_rc "the change runs on the table in another order" "$rc" 0
		if [ "$rc" -eq 0 ]; then
			cc $CFLAGS -I"$RM" -I"$L" "$T/control_points.c" \
			    -o "$W/bin/control_points-reordered-mutant" \
			    >"$W/build-control-points-reordered.log" 2>&1
			rc=$?
			expect_rc "the program of the changed table in another order compiles" \
			    "$rc" 0
			[ "$rc" -eq 0 ] ||
			    sed -n '1,40p' "$W/build-control-points-reordered.log"
			if [ "$rc" -eq 0 ]; then
				reordered_dropped=$(sed -n '2p' \
				    "$W/table-mutation-reordered.txt")
				[ "$reordered_dropped" = "$dropped" ]
				rc=$?
				expect_rc "the change drops the same code point in another order" \
				    "$rc" 0
				python3 -I - "$W/points-production.txt" \
				    "$W/bin/control_points-reordered-mutant" \
				    "$dropped" "$synthetic" <<'PY'
import subprocess, sys
production = open(sys.argv[1]).read().split()
mutant = subprocess.run([sys.argv[2]], capture_output=True,
    text=True).stdout.split()
dropped, synthetic = sys.argv[3], sys.argv[4]
missing = [code for code in production if code not in set(mutant)]
extra = [code for code in mutant if code not in set(production)]
assert missing == [dropped], (missing, dropped)
assert extra == [synthetic], extra
PY
				rc=$?
				expect_rc "the change narrows the range that ends highest" \
				    "$rc" 0
			fi
		fi
	fi
fi
# The case for a C1 control has teeth: a table without the C1 block copies
# the code point through, and the profile diagnostic must catch it.  The
# mutant drops the C1 range from a copy of the table: the range is found by
# its value, so the mutant names no code point of the table.
MC=$W/table-c1-mutant
mkdir -p "$MC"
python3 -I - "$L/control_ranges.h" "$MC/control_ranges.h" \
    "$block_first" "$block_last" <<'PYEOF'
import re, sys
source, target = sys.argv[1], sys.argv[2]
first, last = int(sys.argv[3], 16), int(sys.argv[4], 16)
lines = open(source).read().split("\n")
out = []
dropped = False
for line in lines:
    match = re.search(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", line)
    # Every range that overlaps the block above the ASCII one is dropped:
    # the ends of the block come from the table, so a range that holds
    # the block in another way is dropped as well.
    if match:
        low, high = int(match.group(1), 16), int(match.group(2), 16)
        if low <= last and high >= first:
            dropped = True
            continue
    out.append(line)
assert dropped, "the table of the control code points has no block above ASCII"
open(target, "w").write("\n".join(out))
PYEOF
rc=$?
expect_rc "the table without the C1 controls is written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -I"$O/info" -I"$MC" -I"$L" -I"$SDK" \
	    $INFO_SRCS -L"$O/lib" -lcuda -lthr \
	    -o "$MC/cuda-native-info" >"$MC/build.log" 2>&1
	rc=$?
	expect_rc "the tool of the table without the C1 controls builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MC/build.log"
	if [ "$rc" -eq 0 ]; then
		_raw=$(printf "gb$(utf8_escapes "$block_middle")")
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_raw" \
		    "$MC/cuda-native-info" >"$MC/profile.out" 2>"$MC/profile.err"
		rc=$?
		# The check needs the evidence that the mutant ran and
		# copied the code point through: the tool refused the
		# profile, and the raw bytes of the code point are in the
		# diagnostic.  A mutant that never ran, or one that escaped
		# the code point, does not pass this check.
		if [ "$rc" -eq 0 ]; then
			bad "the profile case catches a table without the C1 controls: the mutant did not refuse the profile"
			sed -n '1,10p' "$MC/profile.err"
		elif grep -qF "\\u$block_middle" "$MC/profile.err"; then
			bad "the profile case catches a table without the C1 controls: the mutant escaped the code point"
			sed -n '1,10p' "$MC/profile.err"
		elif grep -q 'unknown profile' "$MC/profile.err" &&
		    grep -q "$(printf "$(utf8_escapes "$block_middle")")" \
		    "$MC/profile.err"; then
			ok "the profile case catches a table without the C1 controls"
			sed -n '1,10p' "$MC/profile.err"
		else
			bad "the profile case catches a table without the C1 controls: the mutant did not copy the code point through"
			sed -n '1,10p' "$MC/profile.err"
		fi
	fi
fi
# Every code point of the table is escaped, the NUL included: the environment
# cannot carry a NUL, so the code points are checked at the C level, against
# the one table of the tool.
cc $CFLAGS -I"$O/info" -I"$L" -I"$L/cuda-native-info" -I"$SDK" -I"$T" \
    "$T/escape_test.c" "$L/cuda-native-info/escape.c" "$L/cuda_version.c" \
    "$L/cuda_uuid.c" -L"$O/lib" -lcuda -lthr -o "$W/bin/escape_test" \
    >"$W/build-escape.log" 2>&1
rc=$?
expect_rc "the escape test compiles against the tool" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-escape.log"
# The binary must be there.  A test that is not built is not a test, and a
# check that is skipped is a check that cannot fail: the escaping of the
# table would then be checked by nothing.
[ -x "$W/bin/escape_test" ]
rc=$?
expect_rc "the escape test binary is built" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "every code point of the table is escaped" "$W/bin/escape_test"
else
	bad "the escaping of the table of the control code points is not checked"
fi

