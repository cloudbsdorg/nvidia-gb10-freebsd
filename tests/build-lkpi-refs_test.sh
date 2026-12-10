#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Offline tests for scripts/build-lkpi-refs.sh (the LinuxKPI reference modules
# the native-driver guards compare with, Track #2582).  make is a stub found
# through the BLR_MAKE hook (honoured only with GB10_TEST_HOOKS=1): it writes
# the module named by the directory it was asked to build, or fails for the
# ones named in BLR_FAIL.  Scratch files live under work/tmp in this checkout;
# /tmp is never used.
#
# Usage: sh tests/build-lkpi-refs_test.sh
# Exit:  0 when every case passes, 1 otherwise.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
script=$repo/scripts/build-lkpi-refs.sh
mkdir -p "$repo/work/tmp"
W=$(mktemp -d "$repo/work/tmp/blr-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAILS=0
ok() { printf 'PASS %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
has() { grep -Fq -- "$2" "$1"; }

GB10_TEST_HOOKS=1
export GB10_TEST_HOOKS

# The stub make: "make -C DIR ..." with MAKEOBJDIR in the environment.
cat > "$W/fake-make" <<'EOF'
#!/bin/sh
dir=$2
mod=${dir##*/}
echo "make $* SRCTOP=${SRCTOP:-} " >> "$BLR_CALLS"
case " ${BLR_FAIL:-} " in
*" $mod "*) echo "boom in $mod"; exit 1 ;;
esac
[ "${BLR_NOFILE:-}" = "$mod" ] || echo ko > "$MAKEOBJDIR/$mod.ko"
EOF
chmod 755 "$W/fake-make"
BLR_CALLS=$W/calls.log
export BLR_CALLS

mk_sys() { # mk_sys DIR MODULE...
	_d=$1
	shift
	mkdir -p "$_d"
	for _m in "$@"; do mkdir -p "$_d/modules/$_m"; done
}
run() {
	_n=$1
	shift
	"$@" > "$W/out.$_n" 2> "$W/err.$_n"
}

mk_sys "$W/top/sys" linuxkpi linuxkpi_hdmi linuxkpi_video lindebugfs
# 1. Every module that is there is built, in order, and its path printed.
: > "$BLR_CALLS"
run all env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/o1"
expect_rc "the modules of the tree are built" $? 0
want="$W/o1/linuxkpi/linuxkpi.ko
$W/o1/linuxkpi_hdmi/linuxkpi_hdmi.ko
$W/o1/linuxkpi_video/linuxkpi_video.ko
$W/o1/lindebugfs/lindebugfs.ko"
[ "$(cat "$W/out.all")" = "$want" ] && ok "stdout lists exactly the built modules, one per line" || bad "stdout: $(cat "$W/out.all")"
has "$BLR_CALLS" "SRCTOP=$W/top " && ok "SRCTOP is the parent of SYSDIR" || bad "SRCTOP not passed: $(cat "$BLR_CALLS")"
has "$BLR_CALLS" "SYSDIR=$W/top/sys" && ok "SYSDIR is passed to make" || bad "SYSDIR not passed"
! grep -q linuxkpi_wlan "$BLR_CALLS" && ok "a module the tree does not have is not built" || bad "linuxkpi_wlan was built"

# 2. An optional module that fails is named and left out; the run still succeeds.
run opt env BLR_MAKE="$W/fake-make" BLR_FAIL=linuxkpi_hdmi sh "$script" "$W/top/sys" "$W/o2"
expect_rc "an optional module that fails does not fail the run" $? 0
has "$W/err.opt" "linuxkpi_hdmi did not build" && has "$W/err.opt" "boom in linuxkpi_hdmi" && ok "the failed optional module is named with its log tail" || bad "optional failure message"
! has "$W/out.opt" linuxkpi_hdmi.ko && has "$W/out.opt" linuxkpi.ko && ok "the failed module is not listed" || bad "failed module listed"
run optfile env BLR_MAKE="$W/fake-make" BLR_NOFILE=lindebugfs sh "$script" "$W/top/sys" "$W/o2b"
expect_rc "a make that leaves no .ko behind counts as a failed build (optional)" $? 0
has "$W/err.optfile" "lindebugfs did not build" && ok "no .ko: the module is named" || bad "no .ko message"

# 3. Negative: linuxkpi itself must build.
run req env BLR_MAKE="$W/fake-make" BLR_FAIL=linuxkpi sh "$script" "$W/top/sys" "$W/o3"
expect_rc "linuxkpi failing fails the run" $? 1
has "$W/err.req" "linuxkpi.ko did not build" && ok "linuxkpi failure: the message says so" || bad "linuxkpi failure message"
run reqfile env BLR_MAKE="$W/fake-make" BLR_NOFILE=linuxkpi sh "$script" "$W/top/sys" "$W/o3b"
expect_rc "a make that leaves no linuxkpi.ko fails the run" $? 1

# 4. Negative: not a kernel source tree, usage, paths.
mkdir -p "$W/empty/sys"
run notree env BLR_MAKE="$W/fake-make" sh "$script" "$W/empty/sys" "$W/o4"
expect_rc "a tree with no modules/linuxkpi is refused" $? 1
has "$W/err.notree" "not a kernel source tree" && ok "no modules/linuxkpi: the message says so" || bad "not-a-tree message"
run noargs sh "$script"
expect_rc "no arguments is refused" $? 2
run onearg sh "$script" "$W/top/sys"
expect_rc "one argument is refused" $? 2
run relsys sh "$script" sys "$W/o5"
expect_rc "a relative SYSDIR is refused" $? 2
run reloutd sh "$script" "$W/top/sys" out
expect_rc "a relative OUTDIR is refused" $? 2
run dotout sh "$script" "$W/top/sys" "$W/a/../b"
expect_rc "an OUTDIR with .. is refused" $? 2
# OUTDIR is emptied first: it must not be the source tree, hold it or sit in it.
for o in "$W/top/sys" "$W/top" "$W" "$W/top/sys/out"; do
	run overlap env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$o"
	expect_rc "an OUTDIR that overlaps SYSDIR is refused: $o" $? 2
	[ -d "$W/top/sys/modules/linuxkpi" ] && ok "the source tree is still there after $o" || bad "the source tree was removed by OUTDIR $o"
done
# An existing directory this script did not make is refused and left alone; one it made is reused.
mkdir -p "$W/other/keep"
echo data > "$W/other/keep/file"
run foreign env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/other"
expect_rc "an existing OUTDIR without the marker is refused" $? 2
[ -f "$W/other/keep/file" ] && ok "the foreign directory is untouched" || bad "the foreign directory was emptied"
run again env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/o1"
expect_rc "an OUTDIR this script made is rebuilt" $? 0
mkdir -p "$W/parentlink"
ln -s "$W/top" "$W/parentlink/viaTop"
run viaparent env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/parentlink/viaTop/sys/modules"
expect_rc "an OUTDIR reached through a symlinked parent that is not ours is refused" $? 2
[ -d "$W/top/sys/modules/linuxkpi" ] && ok "the source tree survives the symlinked-parent case" || bad "the source tree was removed through a symlinked parent"
mkdir -p "$W/real"
ln -s "$W/real" "$W/linkout"
run linkout env BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/linkout"
expect_rc "a symlink as OUTDIR is refused" $? 1

# 5. The hook is ignored without the switch: the real make is used and fails
# on the stub tree (no real module Makefiles), so linuxkpi.ko does not build.
run nohook env -u GB10_TEST_HOOKS BLR_MAKE="$W/fake-make" sh "$script" "$W/top/sys" "$W/o6"
expect_rc "BLR_MAKE is ignored without GB10_TEST_HOOKS=1" $? 1
! has "$W/err.nohook" "test hook" && ok "no hook announcement without the switch" || bad "hook honoured without the switch"

# 6. The kit test builds the references only when the host has none.
K=$repo/tests/native_tools_kit/suite/05_make_be_clone.sh
has "$K" 'scripts/build-lkpi-refs.sh' && ok "the kit test uses build-lkpi-refs.sh" || bad "the kit test does not use it"
J=$repo/Jenkinsfile
has "$J" "sh 'sh tests/build-lkpi-refs_test.sh'" && ok "Jenkinsfile: this test runs" || bad "Jenkinsfile does not run this test"

echo "failures: $FAILS"
exit "$FAILS"
