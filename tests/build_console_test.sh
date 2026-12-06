#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build_console_test.sh - scripts/build-console.sh builds vt_share.ko and
# nvidia_console.ko with the base LLD, and refuses what it must refuse.
#
#   (a) --help exits 0 and names the log
#   (b) a work root without the prepared NVIDIA tree is refused, exit 1
#   (c) a log path through a symlink is refused, exit 1
#   (d) a source that does not compile fails the build, exit 3, no .ko is kept
#   (g) an nm that fails fails the build, exit 3
#   (f) a vt_share built without its exported symbols fails, exit 3
#   (e) the real build succeeds, both modules exist, both were linked by LLD
#       (skipped, exit 77, when no prepared tree or no kernel sources exist)
#
# Run: sh tests/build_console_test.sh   (TMPDIR defaults to <repo>/tmp; an explicit TMPDIR is honored)

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd -P)
TMPDIR=${TMPDIR:-$REPO/tmp}
mkdir -p "$TMPDIR" || exit 99
export TMPDIR
W=$(mktemp -d "$TMPDIR/build-console-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAIL=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
RC_BUILD_FAILED=3
RC_REFUSED=1

# A private copy of the repository parts the script reads.
mkrepo() {
	mkdir -p "$1/scripts" "$1/src"
	cp "$REPO/scripts/build-console.sh" "$REPO/scripts/lib.sh" "$1/scripts/"
	cp "$REPO/SOURCES" "$1/SOURCES"
	cp -R "$REPO/src/vt-share" "$REPO/src/nvidia-console" "$1/src/"
}

# (a)
out=$(sh "$REPO/scripts/build-console.sh" --help 2>&1); rc=$?
if [ "$rc" -eq 0 ] && printf '%s' "$out" | grep -q 'build-console-<UTC stamp>.log'; then
	ok "--help exits 0 and names the log"
else
	bad "--help: rc=$rc"
fi

# (b)
mkrepo "$W/r1"
GB10_WORK=$W/w1 sh "$W/r1/scripts/build-console.sh" >"$W/b.out" 2>&1; rc=$?
if [ "$rc" -eq "$RC_REFUSED" ] && grep -q 'run scripts/prepare-tree.sh first' "$W/b.out"; then
	ok "a work root without the prepared tree is refused"
else
	bad "missing tree: rc=$rc"
fi

# A fake prepared tree: the header is never compiled in (c) and (d) because
# the build stops before nvidia_console or fails in vt_share first.
fake_tree() {
	mkdir -p "$1/build/tree/common/inc" "$1/logs"
	: > "$1/build/tree/common/inc/nvkms-kapi.h"
}

# (c)
mkrepo "$W/r2"
fake_tree "$W/w2"
mkdir -p "$W/w2/elsewhere"
ln -s "$W/w2/elsewhere" "$W/w2/logs/link"
GB10_WORK=$W/w2 sh "$W/r2/scripts/build-console.sh" "$W/w2/logs/link/x.log" >"$W/c.out" 2>&1; rc=$?
if [ "$rc" -eq "$RC_REFUSED" ] && [ ! -e "$W/w2/elsewhere/x.log" ]; then
	ok "a log path through a symlink is refused"
else
	bad "symlinked log: rc=$rc"
fi

# (d)
if [ -d "${SYSDIR:-/usr/src/sys}/kern" ]; then
	mkrepo "$W/r3"
	fake_tree "$W/w3"
	printf '\nthis is not C;\n' >> "$W/r3/src/vt-share/vt_share_core.c"
	GB10_WORK=$W/w3 sh "$W/r3/scripts/build-console.sh" >"$W/d.out" 2>&1; rc=$?
	if [ "$rc" -eq "$RC_BUILD_FAILED" ] && grep -q 'build: FAILED' "$W/d.out" &&
	    [ ! -e "$W/w3/build/vt_share.ko" ]; then
		ok "a source that does not compile fails the build and leaves no module"
	else
		bad "broken source: rc=$rc"
	fi
else
	echo "skip: no kernel sources at ${SYSDIR:-/usr/src/sys}: case (d)"
fi

# (e)
GBW=${GB10_WORK:-$REPO/work}
if [ -f "$GBW/build/tree/common/inc/nvkms-kapi.h" ] && [ -d "${SYSDIR:-/usr/src/sys}/kern" ]; then
	mkdir -p "$W/w5/build" "$W/w5/logs"
	ln -s "$GBW/build/tree" "$W/w5/build/tree"
	GB10_WORK=$W/w5 sh "$REPO/scripts/build-console.sh" >"$W/e.out" 2>&1; rc=$?
	if [ "$rc" -eq 0 ] && [ -s "$W/w5/build/vt_share.ko" ] &&
	    [ -s "$W/w5/build/nvidia_console.ko" ] &&
	    readelf -p .comment "$W/w5/build/vt_share.ko" | grep -q 'Linker: LLD' &&
	    readelf -p .comment "$W/w5/build/nvidia_console.ko" | grep -q 'Linker: LLD'; then
		ok "the real build makes both modules, linked by LLD"
	else
		bad "real build: rc=$rc"
		sed -n '1,20p' "$W/e.out"
	fi
	# The split files share symbols inside one module: the linked module
	# keeps only what it is meant to export (the kernel linker's namespace is
	# global), and the sets that carry the module metadata.
	vs_global=$(nm -g --defined-only "$W/w5/build/vt_share.ko" | awk '$3 !~ /^__(start|stop)_set_/ {print $3}' | sort | tr '\n' ' ')
	vs_listed="$(printf '%s\n' $(sed -n '/^EXPORT_SYMS=/,/^$/p' "$REPO/src/vt-share/Makefile" | tr -d '\\' | sed 's/EXPORT_SYMS=//') | sort | tr '\n' ' ')"
	nc_global=$(nm -g --defined-only "$W/w5/build/nvidia_console.ko" | awk '$3 !~ /^__(start|stop)_set_/ {print $3}' | tr '\n' ' ')
	if [ "$vs_global" = "$vs_listed" ] && [ -z "$nc_global" ]; then
		ok "the linked modules export only what the Makefile lists"
	else
		bad "module exports differ: vt_share [$vs_global] listed [$vs_listed] nvidia_console [$nc_global]"
	fi
	# (f) a vt_share that does not export its symbols fails the build
	mkrepo "$W/r6"
	sed '/^EXPORT_SYMS=/,/^$/d' "$W/r6/src/vt-share/Makefile" > "$W/r6/Makefile.new"
	mv "$W/r6/Makefile.new" "$W/r6/src/vt-share/Makefile"
	mkdir -p "$W/w6/build" "$W/w6/logs"
	ln -s "$GBW/build/tree" "$W/w6/build/tree"
	GB10_WORK=$W/w6 sh "$W/r6/scripts/build-console.sh" >"$W/f.out" 2>&1; rc=$?
	if [ "$rc" -eq "$RC_BUILD_FAILED" ] && grep -q 'does not export' "$W/f.out" &&
	    grep -q 'EXPORT_SYMS' "$W/f.out" &&
	    [ ! -e "$W/w6/build/nvidia_console.ko" ] && [ ! -e "$W/w6/build/vt_share.ko" ]; then
		ok "a vt_share without its exports fails the build and publishes no module"
	else
		bad "missing exports: rc=$rc"
		sed -n '1,10p' "$W/f.out"
	fi
	# (g) an nm that fails is a failed check, not a pass
	printf '#!/bin/sh\nexit 1\n' > "$W/failing-nm"
	chmod 755 "$W/failing-nm"
	mkdir -p "$W/w7/build" "$W/w7/logs"
	ln -s "$GBW/build/tree" "$W/w7/build/tree"
	NM=$W/failing-nm GB10_WORK=$W/w7 sh "$REPO/scripts/build-console.sh" >"$W/g.out" 2>&1; rc=$?
	if [ "$rc" -eq "$RC_BUILD_FAILED" ] && [ ! -e "$W/w7/build/vt_share.ko" ] &&
	    grep -q "$W/failing-nm failed on .*\.ko; check that NM" "$W/g.out"; then
		ok "a failing nm fails the build"
	else
		bad "failing nm: rc=$rc"
		sed -n '1,10p' "$W/g.out"
	fi
else
	echo "skip: no prepared tree under $GBW/build/tree or no kernel sources: cases (e), (f) and (g)"
	[ "$FAIL" -eq 0 ] && exit 77
fi
[ "$FAIL" -eq 0 ] || exit 1
echo "ok   build_console test suite"
exit 0
