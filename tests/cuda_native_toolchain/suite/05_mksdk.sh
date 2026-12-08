#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 5 of 18: mksdk
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# ---- mksdk.sh ------------------------------------------------------------
SDK=$W/sdk
sh "$CN/mksdk.sh" "$SDK" >"$W/mksdk.log" 2>&1
rc=$?
expect_rc "mksdk.sh builds the tree" $rc 0
if [ $rc -ne 0 ]; then
	sed -n 1,20p "$W/mksdk.log"
	finish
fi
[ -d "$SDK/include" ] && [ -f "$SDK/include/cuda.h" ] && [ -d "$SDK/bin" ] &&
    [ -s "$SDK/nvvm/libdevice/libdevice.10.bc" ]
expect_rc "the tree has include/, bin/ and libdevice.10.bc" $? 0
grep -qx '{"cuda":{"name":"cuda-native","version":"13.0.0"},"cuda_native":{"version":"0.1.0","track":"2380"}}' \
    "$SDK/version.json"
expect_rc "version.json is generated from cuda.h (13.0.0, cuda-native 0.1.0)" $? 0
[ -z "$(find "$(dirname "$SDK")" -maxdepth 1 -name '.mksdk.*')" ]
expect_rc "mksdk.sh leaves no build directory behind" $? 0

sh "$CN/mksdk.sh" "$SDK" >/dev/null 2>&1
expect_rc "mksdk.sh refuses a non-empty output directory" $? 2
sh "$CN/mksdk.sh" >/dev/null 2>&1
expect_rc "mksdk.sh refuses a missing argument" $? 2
sh "$CN/mksdk.sh" -x >/dev/null 2>&1
expect_rc "mksdk.sh refuses an unknown option" $? 2
sh "$CN/mksdk.sh" -h 2>/dev/null | grep -q '^usage: '
expect_rc "mksdk.sh -h prints usage on stdout" $? 0
: >"$W/afile"
sh "$CN/mksdk.sh" "$W/afile" >/dev/null 2>&1
expect_rc "mksdk.sh refuses an output path that is a file" $? 2
ln -s "$W/elsewhere" "$W/sdk-link"
sh "$CN/mksdk.sh" "$W/sdk-link" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/elsewhere" ]
expect_rc "mksdk.sh refuses a symbolic link and writes nothing through it" $? 0
mkdir "$W/elsewhere2"
ln -s "$W/elsewhere2" "$W/sdk-link2"
sh "$CN/mksdk.sh" "$W/sdk-link2/" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ -z "$(ls -A "$W/elsewhere2")" ] && [ -L "$W/sdk-link2" ]
expect_rc "mksdk.sh refuses a symbolic link given with a trailing slash" $? 0
LLVM=$W/nollvm sh "$CN/mksdk.sh" "$W/sdk-nollvm" >/dev/null 2>&1
expect_rc "mksdk.sh refuses when the LLVM tools are missing" $? 2
mkdir "$W/sdk-empty"
sh "$CN/mksdk.sh" "$W/sdk-empty" >/dev/null 2>&1
rc=$?
[ $rc -eq 0 ] && [ -f "$W/sdk-empty/include/cuda.h" ]
expect_rc "mksdk.sh fills an existing empty directory" $? 0

# Fake LLVM installs: an old clang; a clang 23 without the NVPTX target; a
# real clang with an llvm-as that fails, so the run fails after the build
# directory exists and its cleanup is what the check sees.
mkdir -p "$W/llvm19/bin" "$W/llvmbad/bin" "$W/llvmas/bin"
printf '#!/bin/sh\necho "clang version 19.1.7"\n' >"$W/llvm19/bin/clang"
printf '#!/bin/sh\ncase "$1" in --version) echo "clang version 23.1.5"; exit 0;; esac\necho "unknown target triple nvptx64-nvidia-cuda" >&2\nexit 1\n' \
    >"$W/llvmbad/bin/clang"
printf '#!/bin/sh\necho "llvm-as: planted failure" >&2\nexit 1\n' >"$W/llvmas/bin/llvm-as"
ln -s "$LLVM/bin/llvm-as" "$W/llvm19/bin/llvm-as"
ln -s "$LLVM/bin/llvm-as" "$W/llvmbad/bin/llvm-as"
ln -s "$LLVM/bin/clang" "$W/llvmas/bin/clang"
chmod +x "$W/llvm19/bin/clang" "$W/llvmbad/bin/clang" "$W/llvmas/bin/llvm-as"
LLVM=$W/llvm19 sh "$CN/mksdk.sh" "$W/sdk-old" >/dev/null 2>"$W/old.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/sdk-old" ] && grep -q 'set LLVM' "$W/old.err" &&
    grep -q 'now LLVM=' "$W/old.err" &&
    grep -Fq "install LLVM $llvm_min or later (pkg install llvm$llvm_min), or set LLVM to the prefix of another LLVM $llvm_min-or-later install (now LLVM=$W/llvm19)" "$W/old.err"
expect_rc "mksdk.sh refuses a clang older than 23 and names the prefix in its remedy" $? 0

# The test and other callers can ask mksdk.sh for the toolchain decision
# without parsing clang --version or creating an SDK tree.
mkdir "$W/checkllvm"
(cd "$W/checkllvm" && sh "$CN/mksdk.sh" --check-llvm) >"$W/checkllvm.out" 2>"$W/checkllvm.err"
rc=$?
check_major=$(sed -n 's/^llvm: .* clang \([0-9][0-9]*\)$/\1/p' "$W/checkllvm.out")
[ $rc -eq 0 ] && [ -n "$check_major" ] && [ "$check_major" -ge "$llvm_min" ] &&
    [ "$(wc -l <"$W/checkllvm.out")" -eq 1 ] &&
    grep -q "^llvm: $LLVM clang $check_major\$" "$W/checkllvm.out" &&
    [ -z "$(ls -A "$W/checkllvm")" ]
expect_rc "--check-llvm reports the real LLVM, succeeds and creates nothing" $? 0
mkdir "$W/checkllvm-old"
(cd "$W/checkllvm-old" && LLVM=$W/llvm19 sh "$CN/mksdk.sh" --check-llvm) \
    >"$W/checkllvm-old.out" 2>"$W/checkllvm-old.err"
rc=$?
[ $rc -eq 2 ] && grep -qx "llvm: $W/llvm19 clang 19" "$W/checkllvm-old.out" &&
    grep -q 'clang is version 19;' "$W/checkllvm-old.err" &&
    [ -z "$(ls -A "$W/checkllvm-old")" ]
expect_rc "--check-llvm refuses LLVM 19 with the build diagnostic and creates nothing" $? 0

# Run this test as a child with an old clang to pin the skip contract.  The
# child uses the same staged sources and returns 77 after its no-LLVM checks.
# A child never starts another child, including when --check-llvm regresses.
if [ "${CUDA_NATIVE_TEST_CHILD:-0}" = 1 ]; then
	ok "skip-contract children (child run: not repeated)"
else
	ln -s clang "$W/llvm19/bin/clang++"
	CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="$REPO" LLVM="$W/llvm19" sh "$SRC/tests/cuda_native_toolchain_test.sh" >"$W/skip.out" 2>&1
	rc=$?
	[ $rc -eq 77 ] &&
	    grep -q "^skip: no clang $llvm_min or later at $W/llvm19/bin/clang++ (found 19;" "$W/skip.out"
	expect_rc "the no-LLVM skip names the required and found versions" $? 0
	grep -Eq '^[[:space:]]*CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="\$REPO" LLVM="\$W/llvm19" sh "\$SRC/tests/cuda_native_toolchain_test\.sh"' \
	    $(suite_files "$SRC")
	expect_rc "the old-LLVM child is explicitly marked as a child" $? 0
	grep -Eq '^[[:space:]]*CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="\$REPO" LLVM="\$W/llvm19" sh "\$SRC/tests/cuda_native_toolchain_test\.sh"' \
	    $(suite_files "$SRC") &&
	    grep -Eq '^REPO=\$\{CUDA_NATIVE_TEST_REPO:-' "$SRC/tests/cuda_native_toolchain_test.sh"
	expect_rc "the child runs the staged test and receives its source repository" $? 0

	# A usable clang without its companion clang++ is also a named skip.
	mkdir -p "$W/llvm-nocxx/bin"
	ln -s "$LLVM/bin/clang" "$W/llvm-nocxx/bin/clang"
	ln -s "$LLVM/bin/llvm-as" "$W/llvm-nocxx/bin/llvm-as"
	CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="$REPO" LLVM="$W/llvm-nocxx" sh "$SRC/tests/cuda_native_toolchain_test.sh" >"$W/skip-cxx.out" 2>&1
	rc=$?
	[ $rc -eq 77 ] &&
	    grep -Fq "skip: no executable clang++ at $W/llvm-nocxx/bin/clang++" "$W/skip-cxx.out"
	expect_rc "a missing clang++ is a child skip, not a compile failure" $? 0
fi

mkdir -p "$W/fail1/sdk"
LLVM=$W/llvmbad sh "$CN/mksdk.sh" "$W/fail1/sdk" >/dev/null 2>"$W/bad.err"
rc=$?
[ $rc -eq 1 ] && [ "$(ls -A "$W/fail1")" = sdk ] && [ -z "$(ls -A "$W/fail1/sdk")" ] &&
    grep -q 'unknown target triple' "$W/bad.err" && grep -q 'set LLVM' "$W/bad.err"
expect_rc "a clang without NVPTX: rc 1, the cause and the remedy shown, nothing left" $? 0
LLVM=$W/llvmbad sh "$CN/mksdk.sh" "$W/fail3/a/sdk" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/fail3" ]
expect_rc "a refused clang creates no parent directories" $? 0
mkdir "$W/fail2"
LLVM=$W/llvmas sh "$CN/mksdk.sh" "$W/fail2/sdk" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/fail2/sdk" ] && [ -z "$(ls -A "$W/fail2")" ]
expect_rc "a run that fails after the build directory exists leaves nothing behind" $? 0
sh "$CN/mksdk.sh" "$W/fail1/sdk" >/dev/null 2>&1
expect_rc "the same directory builds on the next run" $? 0

# OUT changes while the tree is built: an llvm-as that runs the real one and
# then plants a directory, or a symbolic link, where the tree is to go.
# Time: O(1) per case.  Space: O(tree).
mkdir -p "$W/llvmrace/bin" "$W/llvmlink/bin" "$W/llvmfile/bin"
ln -s "$LLVM/bin/clang" "$W/llvmrace/bin/clang"
ln -s "$LLVM/bin/clang" "$W/llvmlink/bin/clang"
ln -s "$LLVM/bin/clang" "$W/llvmfile/bin/clang"
printf '#!/bin/sh\n"%s/bin/llvm-as" "$@" || exit 1\n: >"%s/file/sdk"\n' \
    "$LLVM" "$W" >"$W/llvmfile/bin/llvm-as"
chmod +x "$W/llvmfile/bin/llvm-as"
printf '#!/bin/sh\n"%s/bin/llvm-as" "$@" || exit 1\nmkdir -p "%s/race/sdk/held"\n' \
    "$LLVM" "$W" >"$W/llvmrace/bin/llvm-as"
printf '#!/bin/sh\n"%s/bin/llvm-as" "$@" || exit 1\nmkdir -p "%s/linked"\nln -s "%s/linked" "%s/link/sdk"\n' \
    "$LLVM" "$W" "$W" "$W" >"$W/llvmlink/bin/llvm-as"
chmod +x "$W/llvmrace/bin/llvm-as" "$W/llvmlink/bin/llvm-as"
mkdir "$W/race" "$W/link"
LLVM=$W/llvmrace sh "$CN/mksdk.sh" "$W/race/sdk" >/dev/null 2>"$W/race.err"
rc=$?
[ $rc -eq 1 ] && [ "$(ls -A "$W/race/sdk")" = held ] &&
    [ -z "$(find "$W/race" -name '.mksdk.*')" ] && grep -q 'no longer empty' "$W/race.err"
expect_rc "a directory filled during the build: rc 1, the tree is not put into it" $? 0
LLVM=$W/llvmlink sh "$CN/mksdk.sh" "$W/link/sdk" >/dev/null 2>"$W/link.err"
rc=$?
[ $rc -eq 1 ] && [ -z "$(ls -A "$W/linked")" ] &&
    [ -z "$(find "$W/link" -name '.mksdk.*')" ] && grep -q 'symbolic link' "$W/link.err"
expect_rc "a symbolic link planted during the build: rc 1, nothing written through it" $? 0
# A file planted at OUT makes the rename fail: the failure is reported with
# the remedy, and the build directory is removed.
mkdir "$W/file"
LLVM=$W/llvmfile sh "$CN/mksdk.sh" "$W/file/sdk" >/dev/null 2>"$W/file.err"
rc=$?
[ $rc -eq 1 ] && [ -f "$W/file/sdk" ] && [ ! -s "$W/file/sdk" ] &&
    [ -z "$(find "$W/file" -name '.mksdk.*')" ] &&
    grep -q 'cannot put the tree at' "$W/file.err" && grep -q 'run mksdk.sh again' "$W/file.err" &&
    grep -q 'mv:' "$W/file.err"
expect_rc "a file planted during the build: rc 1, remedy and mv's own error, nothing left" $? 0

# Exercise the rename into a directory that appeared after the rmdir check.
# Fail closed: keep the caller's entry and any nested copy, and name the copy.
cp -R "$CN" "$W/cn-nested"
sed -i '' '/^if ! .*mv -h /i\
mkdir -p "$OUT/held"
' "$W/cn-nested/mksdk.sh"
sh "$W/cn-nested/mksdk.sh" "$W/race2/sdk" >/dev/null 2>"$W/race2.err"
rc=$?
race2_name=$(find "$W/race2/sdk" -mindepth 1 -maxdepth 1 -type d -name '.mksdk.*' | sed -n 1p)
race2_count=$(find "$W/race2/sdk" -mindepth 1 -maxdepth 1 -type d -name '.mksdk.*' | wc -l)
[ $rc -eq 1 ] && [ -d "$W/race2/sdk/held" ] && [ "$race2_count" -eq 1 ] &&
    [ -n "$race2_name" ] && grep -Fq "a copy may be left at $race2_name" "$W/race2.err" &&
    [ -z "$(find "$W/race2" -mindepth 1 -maxdepth 1 -name '.mksdk.*')" ]
expect_rc "a nested post-mv tree is left in place and its path is named" $? 0

# If OUT becomes a link after mv, the post-mv cleanup must not follow it.
cp -R "$CN" "$W/cn-postlink"
sed -i '' "/^if \[ -L \"\$OUT\" \]/i\\
mv \"\$OUT\" \"\$OUT.moved\"; mkdir -p \"$W/victim/\${NEW##*/}\"; ln -s \"$W/victim\" \"\$OUT\"
" "$W/cn-postlink/mksdk.sh"
sh "$W/cn-postlink/mksdk.sh" "$W/postlink/sdk" >/dev/null 2>"$W/postlink.err"
rc=$?
victim_name=$(ls -A "$W/victim" 2>/dev/null)
[ $rc -eq 1 ] && [ -n "$victim_name" ] && [ -d "$W/victim/$victim_name" ] &&
    grep -q 'changed during the build' "$W/postlink.err"
expect_rc "post-mv cleanup never removes a tree through a symbolic link" $? 0

# An unreadable OUT makes ls fail; that is not proof that OUT is empty.
mkdir -p "$W/llvmperm/bin"
ln -s "$LLVM/bin/clang" "$W/llvmperm/bin/clang"
printf '#!/bin/sh\n"%s/bin/llvm-as" "$@" || exit 1\nmkdir -p "%s/perm/sdk/x"\nchmod 000 "%s/perm/sdk"\n' \
    "$LLVM" "$W" "$W" >"$W/llvmperm/bin/llvm-as"
chmod +x "$W/llvmperm/bin/llvm-as"
# A skip is not a pass: the helper counts it without changing PASS.
skip_pass=$PASS
skip_total=$SKIP
skip_check "skip counter self-test" >"$W/skip-check.out" 2>&1
skip_rc=$?
[ $skip_rc -eq 0 ] && [ "$PASS" -eq "$skip_pass" ] &&
    [ "$SKIP" -eq $((skip_total + 1)) ] && grep -qx 'skip skip counter self-test' "$W/skip-check.out" &&
    grep -Eq '^[[:space:]]*skip_check "an unreadable output directory is not called empty \(root\)"[[:space:]]*$' $(suite_files "$SRC")
skip_test_rc=$?
SKIP=$skip_total
expect_rc "skip_check counts a skip, not a pass, and handles the root case" $skip_test_rc 0
if [ "$(id -u)" -eq 0 ]; then
	skip_check "an unreadable output directory is not called empty (root)"
else
	LLVM=$W/llvmperm sh "$CN/mksdk.sh" "$W/perm/sdk" >/dev/null 2>"$W/perm.err"
	rc=$?
	chmod 755 "$W/perm/sdk"
	[ $rc -eq 1 ] && grep -q 'cannot read' "$W/perm.err" &&
	    ! grep -q 'the empty' "$W/perm.err"
	expect_rc "an unreadable output directory is not called empty" $? 0
fi
