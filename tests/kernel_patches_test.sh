#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# kernel_patches_test.sh - checks for kernel-patches/: the series, the
# README, the manual page and apply.sh.
#
# Usage: sh tests/kernel_patches_test.sh [SRCDIR]
#   SRCDIR (or KERNEL_PATCHES_SRC in the environment): a FreeBSD source
#   tree; every patch in the series must pass apply.sh -n against it.
#   Without one that check is skipped (make test runs without a tree).
#
# Always checked:
#   (a) the series names at least one patch, every name is a file in
#       kernel-patches/, and every *.diff below it is in the series;
#   (b) README.md names every patch in the series;
#   (c) every sysctl or tunable a patch adds (SYSCTL_* lines with a parent and
#       a name) is named in README.md and in kernel-patches.7;
#   (d) every path a patch names is relative with no "..";
#   (e) the series is a stack: no two patches create the same file, and a
#       patch changes a file another patch creates only after it;
#   (f) mandoc -T lint passes on kernel-patches.7 (when mandoc exists);
#   (g) apply.sh on a scratch tree with its own series: a dry run changes
#       nothing; apply, a second apply (skips), revert (back to the
#       original bytes); a patch with a bad hunk stops the whole run with
#       status 1 before any file changes, and leaves no .rej or .orig;
#       a new-file patch over an existing file is refused; a path outside
#       the tree is refused; the failure hint names git only for a git tree;
#       a stack (a patch on a file an earlier patch creates) is checked in
#       order, skipped when in, applied from where the tree stands, taken
#       out last first, and refused when only its top is in the tree;
#   (h) README.md runs no git clean or checkout . on an unguarded $SRC;
#   (i) the framework and the fixes name no platform: the lines the series
#       adds outside the platform directories, the documentation and the
#       tests do not say Altra or Ampere, and sys/conf/files.arm64 gets one
#       line for the platform;
#   (j) each fix asks the registry for its quirk by the bit;
#   (k) both knobs of the memory patch have the words auto, off and on;
#   (l) README.md step 9 selects the stock kernel with -x kernel.
#
# Scratch files go under an mktemp(1) directory in
# ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/tmp, removed on exit; never /tmp.

set -u
LC_ALL=C
export LC_ALL

repo=$(cd -- "$(dirname -- "$0")/.." && pwd) || exit 1
kp=$repo/kernel-patches
fails=0
ok() { printf 'ok    %s\n' "$*"; }
bad() { printf 'FAIL  %s\n' "$*"; fails=$((fails + 1)); }

base=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/tmp
mkdir -p -- "$base" || exit 1
t=$(mktemp -d "$base/kernel_patches_test.XXXXXX") || exit 1
trap 'rm -rf -- "$t"' EXIT

list=$(sed -e 's/#.*//' -e 's/[[:space:]]*$//' -e '/^$/d' "$kp/series")

# paths_of PATCH: the files a patch changes or creates ("+++ b/<path>").
paths_of() {
	sed -n 's/^+++ b\/\([^	]*\).*/\1/p' "$kp/$1"
}
# created_by PATCH: the files a patch creates ("--- /dev/null" entries).
created_by() {
	awk '/^--- \/dev\/null/ { n = 1; next }
	    n && /^\+\+\+ / { sub(/^\+\+\+ b\//, ""); sub(/\t.*/, ""); print }
	    { n = 0 }' "$kp/$1"
}
# added_lines PATCH PATHREGEX: the lines PATCH adds to files whose path
# matches PATHREGEX (the +++ line is the start of a file's section).
added_lines() {
	awk -v re="$2" '/^\+\+\+ b\// { f = $2; sub(/^b\//, "", f); on = (f ~ re); next }
	    /^--- / { next }
	    on && /^\+/ { print substr($0, 2) }' "$kp/$1"
}

# (a)
if [ -n "$list" ]; then ok "series lists $(printf '%s\n' "$list" | wc -l | tr -d ' ') patches"
else bad "series lists no patches"; fi
for p in $list; do
	[ -f "$kp/$p" ] || bad "series names $p, which is missing"
done
for b in $(cd "$kp" && find . -name '*.diff' | sed 's|^\./||' | sort); do
	printf '%s\n' "$list" | grep -qxF -- "$b" || bad "$b is not in the series"
done

# (b)
for p in $list; do
	if grep -qF -- "$p" "$kp/README.md"; then ok "README names $p"
	else bad "README does not name $p"; fi
done

# (c) SYSCTL_<type>(_parent_path, OID_AUTO, name, ...) -> parent.path.name
names=$(for p in $list; do
	sed -n 's/^+SYSCTL_[A-Z0-9]*(_\([a-z0-9_]*\), *OID_AUTO, *\([a-z0-9_]*\),.*/\1 \2/p' "$kp/$p"
done | while read -r parent leaf; do
	printf '%s.%s\n' "$(printf '%s' "$parent" | tr _ .)" "$leaf"
done)
[ -n "$names" ] || bad "found no sysctls in the patches (the parser is broken)"
for n in $names; do
	grep -qF -- "$n" "$kp/README.md" && ok "README documents $n" ||
	    bad "README does not document $n"
	grep -qF -- "$(printf '%s' "$n" | sed 's/_/\\_/g')" "$kp/kernel-patches.7" ||
	    grep -qF -- "$n" "$kp/kernel-patches.7" ||
	    bad "kernel-patches.7 does not document $n"
done

# (d)
for p in $list; do
	paths=$(sed -n -e 's/^--- \([^	]*\).*/\1/p' -e 's/^+++ \([^	]*\).*/\1/p' "$kp/$p" |
	    grep -v '^/dev/null$' | sed 's|^[ab]/||' | sort -u)
	[ -n "$paths" ] || bad "$p names no files"
	for f in $paths; do
		case $f in
		/*|..|../*|*/../*|*/..) bad "$p names $f, outside the tree" ;;
		esac
	done
done
ok "patch paths checked"

# (e) creators: "<index> <path>" for every file a patch creates.
i=0
: > "$t/creators"
for p in $list; do
	i=$((i + 1))
	for f in $(created_by "$p"); do
		if grep -q " $f\$" "$t/creators"; then
			bad "$f is created by two patches (the second is $p)"
		fi
		printf '%s %s\n' "$i" "$f" >> "$t/creators"
	done
done
i=0
for p in $list; do
	i=$((i + 1))
	for f in $(paths_of "$p"); do
		c=$(sed -n "s/^\\([0-9]*\\) $(printf '%s' "$f" | sed 's/[.[\*^$/]/\\&/g')\$/\\1/p" "$t/creators" | head -n 1)
		[ -n "$c" ] || continue
		[ "$c" -lt "$i" ] || [ "$c" -eq "$i" ] ||
		    bad "$p changes $f, which a later patch creates"
	done
done
ok "the series is a stack: every file is created before it is changed"

# (f)
if command -v mandoc >/dev/null 2>&1; then
	if out=$(mandoc -T lint -W warning "$kp/kernel-patches.7" 2>&1) && [ -z "$out" ]; then
		ok "mandoc -T lint kernel-patches.7"
	else
		bad "mandoc -T lint kernel-patches.7: $out"
	fi
else
	printf 'skip  mandoc not installed\n'
fi

# (g) apply.sh against a scratch tree and a scratch series.
mkdir -p "$t/kp" "$t/src/sys/conf" "$t/src/sys/sys" "$t/src/sys/dev"
cp -- "$kp/apply.sh" "$t/kp/apply.sh"
: > "$t/src/sys/conf/newvers.sh"
printf '#define __FreeBSD_version 1600000\n' > "$t/src/sys/sys/param.h"
printf 'one\ntwo\nthree\nfour\n' > "$t/src/sys/dev/a.c"
cat > "$t/kp/01-good.diff" <<'EOF'
Subject: a header line that says failed and fuzz, which apply.sh must ignore

--- a/sys/dev/a.c
+++ b/sys/dev/a.c
@@ -1,4 +1,4 @@
 one
-two
+TWO
 three
 four
--- /dev/null
+++ b/sys/dev/new.c
@@ -0,0 +1,1 @@
+new
EOF
cat > "$t/kp/02-bad.diff" <<'EOF'
--- a/sys/dev/a.c
+++ b/sys/dev/a.c
@@ -2,3 +2,3 @@
 TWO
-not-there
+x
 four
EOF
printf '01-good.diff\n' > "$t/kp/series"
orig=$(cat "$t/src/sys/dev/a.c")
snap() { (cd "$t/src" && find . -type f | sort | xargs cat | cksum); }
s0=$(snap)

sh "$t/kp/apply.sh" -n "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(snap)" = "$s0" ] && ok "apply.sh -n changes nothing" ||
    bad "apply.sh -n: rc $rc or the tree changed: $(cat "$t/out")"
left=$(find "$t/src" -name '.kernel-patches.*')
[ -z "$left" ] && ok "apply.sh removes its scratch directory" || bad "scratch directory left: $left"

sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -qx TWO "$t/src/sys/dev/a.c" && [ -f "$t/src/sys/dev/new.c" ] &&
    ok "apply.sh applies" || bad "apply.sh apply: rc $rc: $(cat "$t/out")"
s1=$(snap)

sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -q 'already applied' "$t/out" && [ "$(snap)" = "$s1" ] &&
    ok "apply.sh twice skips" || bad "apply.sh second run: rc $rc: $(cat "$t/out")"

sh "$t/kp/apply.sh" -R "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(cat "$t/src/sys/dev/a.c")" = "$orig" ] && [ ! -e "$t/src/sys/dev/new.c" ] &&
    ok "apply.sh -R reverts" || bad "apply.sh -R: rc $rc: $(cat "$t/out")"

# The good patch first, then the bad one: nothing may change at all.
printf '01-good.diff\n02-bad.diff\n' > "$t/kp/series"
s0=$(snap)
sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && grep -q '02-bad.diff.*DOES NOT APPLY' "$t/out" && [ "$(snap)" = "$s0" ] &&
    ok "apply.sh stops on a reject before changing anything" ||
    bad "apply.sh with a reject: rc $rc: $(cat "$t/out")"
left=$(find "$t/src" -name '*.rej' -o -name '*.orig' -o -name '.kernel-patches.*')
[ -z "$left" ] && ok "no .rej or .orig files" || bad "left behind: $left"
sed -n '/^patch_in()/,/^}/p' "$t/kp/apply.sh" | grep -qF -- '-r -' &&
    ok "patch_in sends rejects to its output with -r -" ||
    bad "patch_in does not pass -r - to patch"

printf '01-good.diff\n' > "$t/kp/series"
printf 'other\n' > "$t/src/sys/dev/new.c"
sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && grep -q 'already in the tree' "$t/out" && grep -qx two "$t/src/sys/dev/a.c" &&
    [ "$(cat "$t/src/sys/dev/new.c")" = other ] &&
    ok "apply.sh refuses a new file over an existing one" ||
    bad "apply.sh new file over existing: rc $rc: $(cat "$t/out")"
rm -f -- "$t/src/sys/dev/new.c"

sh "$t/kp/apply.sh" "$t/src" 03-missing.diff > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && ok "apply.sh refuses a patch not in the series" ||
    bad "apply.sh unknown patch: rc $rc"

# A patch that names a path outside the tree is refused before anything runs.
mkdir -p "$t/outside"
printf 'keep\n' > "$t/outside/escape"
cat > "$t/kp/04-escape.diff" <<'EOF'
--- a/../outside/escape
+++ b/../outside/escape
@@ -1 +1 @@
-keep
+changed
EOF
printf '04-escape.diff\n' > "$t/kp/series"
s0=$(snap)
sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && grep -q 'refuses a path outside the tree' "$t/out" && [ "$(snap)" = "$s0" ] &&
    [ "$(cat "$t/outside/escape")" = keep ] &&
    ok "apply.sh refuses a path outside the tree" ||
    bad "apply.sh path escape: rc $rc: $(cat "$t/out")"

# The failure hint names git only for a git tree (the scratch tree has no .git).
printf '02-bad.diff\n' > "$t/kp/series"
sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1
if grep -q 'git -C' "$t/out"; then bad "apply.sh suggests git for a tree without .git"
else ok "apply.sh gives the src.txz hint for a tree without .git"; fi
mkdir "$t/src/.git"
sh "$t/kp/apply.sh" "$t/src" > "$t/out" 2>&1
grep -q 'git -C' "$t/out" && ok "apply.sh gives the git hint for a git tree" ||
    bad "apply.sh gives no git hint for a git tree: $(cat "$t/out")"
rmdir "$t/src/.git"

# A stack: 11-base creates stack/b.c and changes a.c, 12-top changes stack/b.c
# (a file only 11-base makes, so 12-top fits no tree without it) and a.c again.
mkdir -p "$t/stk/sys/conf" "$t/stk/sys/sys" "$t/stk/sys/dev"
: > "$t/stk/sys/conf/newvers.sh"
printf '#define __FreeBSD_version 1600000\n' > "$t/stk/sys/sys/param.h"
printf 'one\ntwo\nthree\nfour\n' > "$t/stk/sys/dev/a.c"
cat > "$t/kp/11-base.diff" <<'EOF'
--- a/sys/dev/a.c
+++ b/sys/dev/a.c
@@ -1,4 +1,5 @@
 one
 two
+base
 three
 four
--- /dev/null
+++ b/sys/dev/b.c
@@ -0,0 +1,3 @@
+first
+second
+third
EOF
cat > "$t/kp/12-top.diff" <<'EOF'
--- a/sys/dev/a.c
+++ b/sys/dev/a.c
@@ -1,5 +1,6 @@
 one
 two
 base
+top
 three
 four
--- a/sys/dev/b.c
+++ b/sys/dev/b.c
@@ -1,3 +1,4 @@
 first
 second
+between
 third
EOF
printf '11-base.diff\n12-top.diff\n' > "$t/kp/series"
cp "$t/stk/sys/dev/a.c" "$t/stk/a.orig"
ssnap() { (cd "$t/stk" && find . -type f ! -name a.orig | sort | xargs cat | cksum); }
z0=$(ssnap)
sh "$t/kp/apply.sh" -n "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -q '12-top.diff.*dry run ok' "$t/out" && [ "$(ssnap)" = "$z0" ] &&
    ok "a stack: the dry run checks the top patch on the result of the base" ||
    bad "stack dry run: rc $rc: $(cat "$t/out")"
sh "$t/kp/apply.sh" "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -qx top "$t/stk/sys/dev/a.c" && grep -qx between "$t/stk/sys/dev/b.c" &&
    ok "a stack: both patches apply, in order" || bad "stack apply: rc $rc: $(cat "$t/out")"
z1=$(ssnap)
sh "$t/kp/apply.sh" "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(grep -c 'already applied' "$t/out")" = 2 ] && [ "$(ssnap)" = "$z1" ] &&
    ok "a stack: a second run skips both" || bad "stack second run: rc $rc: $(cat "$t/out")"
sh "$t/kp/apply.sh" -R "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && cmp -s "$t/stk/sys/dev/a.c" "$t/stk/a.orig" && [ ! -e "$t/stk/sys/dev/b.c" ] &&
    [ "$(ssnap)" = "$z0" ] && ok "a stack: -R takes the top out first and leaves the tree as it was" ||
    bad "stack revert: rc $rc: $(cat "$t/out")"
# only the base is in the tree: the run applies the top from there
sh "$t/kp/apply.sh" "$t/stk" 11-base.diff > "$t/out" 2>&1
sh "$t/kp/apply.sh" "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -q '11-base.diff.*already applied' "$t/out" && grep -qx top "$t/stk/sys/dev/a.c" &&
    ok "a stack: with the base in, the run applies the top" || bad "stack from the middle: rc $rc: $(cat "$t/out")"
sh "$t/kp/apply.sh" -R "$t/stk" > /dev/null 2>&1
# the base is in but its file was changed by hand: the run is refused whole
sh "$t/kp/apply.sh" "$t/stk" 11-base.diff > /dev/null 2>&1
printf 'first\nCHANGED\nthird\n' > "$t/stk/sys/dev/b.c"
z0=$(ssnap)
sh "$t/kp/apply.sh" "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && [ "$(ssnap)" = "$z0" ] &&
    ok "a stack: a base that was edited by hand stops the run before it changes anything" ||
    bad "stack with an edited base: rc $rc: $(cat "$t/out")"

# -R on a tree where nothing is in: nothing to revert, status 0, nothing changes.
rm -rf "$t/stk/sys/dev"
mkdir -p "$t/stk/sys/dev"
cp "$t/stk/a.orig" "$t/stk/sys/dev/a.c"
z0=$(ssnap)
sh "$t/kp/apply.sh" -R "$t/stk" > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(ssnap)" = "$z0" ] && ! grep -qE ' (reverted|applied)$' "$t/out" &&
    ok "a stack: -R on a tree with nothing in changes nothing and says so" ||
    bad "stack -R on a clean tree: rc $rc: $(cat "$t/out")"
# -R naming the base while the top is in: refused, nothing changes.
sh "$t/kp/apply.sh" "$t/stk" > /dev/null 2>&1
z1=$(ssnap)
sh "$t/kp/apply.sh" -R "$t/stk" 11-base.diff > "$t/out" 2>&1; rc=$?
[ "$rc" = 1 ] && [ "$(ssnap)" = "$z1" ] && grep -q 'top of the stack' "$t/out" &&
    ok "a stack: -R naming the base under the top is refused whole" ||
    bad "stack -R of the base: rc $rc: $(cat "$t/out")"
# the message of that refusal carries the patch count
grep -qE 'of [0-9]+ patches' "$t/out" && ok "a stack: the refusal of -R says how many patches are in" ||
    bad "stack -R refusal does not say how many patches are in: $(cat "$t/out")"
# -R naming only the top takes just it out.
sh "$t/kp/apply.sh" -R "$t/stk" 12-top.diff > "$t/out" 2>&1; rc=$?
[ "$rc" = 0 ] && ! grep -qx top "$t/stk/sys/dev/a.c" && grep -qx base "$t/stk/sys/dev/a.c" &&
    ok "a stack: -R naming the top takes it out and leaves the base" ||
    bad "stack -R of the top: rc $rc: $(cat "$t/out")"
sh "$t/kp/apply.sh" -R "$t/stk" > /dev/null 2>&1

# README: every command that throws local changes away is guarded against an
# unset SRC (git -C "" runs in the current directory).
if grep -nE 'git -C "\$SRC" (clean|checkout \.)' "$kp/README.md" > "$t/out"; then
	bad "README runs git clean or checkout . on an unguarded \$SRC: $(cat "$t/out")"
else
	ok "README guards git clean and checkout . with \${SRC:?}"
fi

# (i) No platform name in the code outside the platform's directories.  The
# platform directories (sys/arm64/<vendor>/<processor> and their tests), the
# documentation and the manual pages may name it; sys/conf/files.arm64 has
# one include line for it.
code='^(sys/|tests/sys/)'
skip='^(sys/arm64/ampere/|tests/sys/platformquirks/ampere/|share/|etc/)'
found=
for p in $list; do
	for f in $(paths_of "$p"); do
		case $f in
		sys/conf/files.arm64) continue ;;
		esac
		printf '%s\n' "$f" | grep -Eq "$code" || continue
		printf '%s\n' "$f" | grep -Eq "$skip" && continue
		# every added line of this file
		hits=$(added_lines "$p" "^$(printf '%s' "$f" | sed 's/[.[\*^$/]/\\&/g')\$" |
		    grep -iE 'altra|ampere' | head -n 1)
		[ -z "$hits" ] || found="$found $f"
	done
done
# tests of the framework and of the fixes may use the platform as a fixture
# only in their own platform directory; the test files that say it are
# listed here on purpose: the table test of the host bridges
found=$(printf '%s\n' $found | grep -v '^tests/sys/pci/pci_host_generic_quirks_test.c$' |
    grep -v '^tests/sys/platformquirks/\(Makefile\|Kyuafile\)$' | tr '\n' ' ')
[ -z "$found" ] && ok "no platform name in the framework or the fixes (outside tests that say it on purpose)" ||
    bad "a platform name is in: $found"
nfiles=$(for p in $list; do added_lines "$p" '^sys/conf/files\.arm64$'; done |
    grep -ciE 'altra|ampere' | tr -d ' ')
[ "$nfiles" = 1 ] && ok "sys/conf/files.arm64 gets one line for the platform" ||
    bad "sys/conf/files.arm64 gets $nfiles lines that name the platform, not one"

# (j) The fixes ask the registry by the bit.
chk_ask() {	# chk_ask PATCH PATHREGEX NEEDLE WHAT
	if added_lines "$1" "$2" | grep -qF -- "$3"; then ok "$4"
	else bad "$4: $3 is not in $1"; fi
}
chk_ask pci/01-ecam-32bit-reads.diff '^sys/dev/pci/pci_host_generic\.c$' \
    'platform_quirk_enabled(PQ_PCIE_ECAM_32BIT_READS)' \
    "the PCIe patch asks the registry for the ECAM quirk by its bit"
chk_ask memory/01-forced-device-mappings.diff '^sys/compat/linuxkpi/' \
    'platform_pcie_mappings_peek' \
    "the memory patch asks the registry for the forced mappings, not for a platform"
chk_ask pci/01-ecam-32bit-reads.diff '^sys/arm64/ampere/altra/altra_pcie_host\.c$' \
    'PQ_PCIE_ECAM_32BIT_READS' "the platform asks for the ECAM quirk in its own directory"
chk_ask memory/01-forced-device-mappings.diff '^sys/arm64/ampere/altra/altra_memory\.c$' \
    'PQ_PCIE_DEVICE_MAPPINGS | PQ_ALIGN_FIXUP' \
    "the platform asks for the two memory quirks in its own directory"

# (k) The words of the two knobs.
for w in auto off on; do
	if added_lines memory/01-forced-device-mappings.diff '^sys/dev/platform_quirks/' | grep -qF "\"$w\""; then
		ok "the memory patch has the knob word \"$w\""
	else
		bad "the memory patch lacks the knob word \"$w\""
	fi
done

# (l) An update starts by selecting the stock kernel.
if sed -n '/^### 9\./,/^## /p' "$kp/README.md" | grep -qF -- '-x kernel'; then
	ok "README step 9 selects the stock kernel"
else
	bad "README step 9 lacks -x kernel"
fi

# Optional: the real series against a real tree.
tree=${1:-${KERNEL_PATCHES_SRC:-}}
if [ -n "$tree" ]; then
	if sh "$kp/apply.sh" -n "$tree" > "$t/out" 2>&1; then
		ok "every patch passes apply.sh -n on $tree"
	else
		bad "apply.sh -n $tree: $(cat "$t/out")"
	fi
else
	printf 'skip  no source tree given (sh %s SRCDIR, or KERNEL_PATCHES_SRC=)\n' "$0"
fi

printf 'kernel_patches_test: %s failed\n' "$fails"
[ "$fails" = 0 ]
