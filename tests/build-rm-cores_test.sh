#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Offline tests for scripts/build-rm-cores.sh (the RM core objects the native
# tools kit test links against, Track #2582).  The step scripts are stubs
# found through the BRC_SCRIPTS hook (honoured only with GB10_TEST_HOOKS=1):
# each logs its call and writes the object the real one would.  Scratch files
# live under work/tmp in this checkout; /tmp is never used.
#
# Usage: sh tests/build-rm-cores_test.sh
# Exit:  0 when every case passes, 1 otherwise.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
script=$repo/scripts/build-rm-cores.sh
mkdir -p "$repo/work/tmp"
W=$(mktemp -d "$repo/work/tmp/brc-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAILS=0
ok() { printf 'PASS %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
has() { grep -Fq -- "$2" "$1"; }

GB10_TEST_HOOKS=1
export GB10_TEST_HOOKS

# mk_steps DIR: stub step scripts.  They log "<name> <args>" to $BRC_CALLS,
# make the objects the real ones make, and can be told to fail through
# BRC_FAIL=<name> or to exit with BRC_SHIM_RC from the shim.
mk_steps() {
	mkdir -p "$1"
	cat > "$1/prepare-tree.sh" <<'EOF'
#!/bin/sh
echo "prepare-tree $*" >> "$BRC_CALLS"
[ "${BRC_FAIL:-}" = prepare-tree ] && { echo "prepare-tree: boom"; exit 1; }
mkdir -p "$GB10_WORK/build/tree"
EOF
	cat > "$1/build-rmcore.sh" <<'EOF'
#!/bin/sh
echo "build-rmcore $*" >> "$BRC_CALLS"
case "$*" in
*nvidia-modeset*)
	[ "${BRC_FAIL:-}" = rmcore-modeset ] && { echo "modeset: boom"; exit 1; }
	[ "${BRC_NO_MODESET:-}" = 1 ] || echo core > "$GB10_WORK/build/nv-modeset-kernel-${BRC_OBJARCH:-aarch64}.o"
	;;
*)
	[ "${BRC_FAIL:-}" = rmcore ] && { echo "rmcore: boom"; exit 1; }
	echo core > "$GB10_WORK/build/nv-kernel-aarch64.o"
	;;
esac
EOF
	cat > "$1/build-shim.sh" <<'EOF'
#!/bin/sh
echo "build-shim SYSDIR=${SYSDIR:-} $*" >> "$BRC_CALLS"
exit "${BRC_SHIM_RC:-3}"
EOF
	cat > "$1/build-stubs.sh" <<'EOF'
#!/bin/sh
echo "build-stubs $*" >> "$BRC_CALLS"
[ "${BRC_FAIL:-}" = stubs ] && { echo "stubs: boom"; exit 1; }
[ "${BRC_NO_GB10:-}" = 1 ] || echo core > "$GB10_WORK/build/nv-kernel-gb10.o"
EOF
	chmod 755 "$1"/*.sh
}
mk_work() { mkdir -p "$1/sources"; }
# run NAME ARGS...: stdout+stderr in $W/out.NAME
run() {
	_n=$1
	shift
	"$@" > "$W/out.$_n" 2>&1
}

mk_steps "$W/steps"
BRC_CALLS=$W/calls.log
export BRC_CALLS

# 1. The whole chain, in make's order, with SYSDIR passed to the shim.
mk_work "$W/w1"
: > "$BRC_CALLS"
run chain env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 SYSDIR=/the/sys sh "$script" "$W/w1"
expect_rc "the chain succeeds when every step does" $? 0
order=$(sed 's/ .*//' "$BRC_CALLS" | tr '\n' ' ')
[ "$order" = "prepare-tree build-rmcore build-shim build-stubs build-rmcore " ] && ok "the steps run in make's order" || bad "step order: $order"
has "$BRC_CALLS" "build-rmcore --core=nvidia-modeset" && ok "the modeset core is the second build-rmcore" || bad "no modeset build"
has "$BRC_CALLS" "build-shim SYSDIR=/the/sys" && ok "SYSDIR reaches the shim" || bad "SYSDIR did not reach the shim"
has "$W/out.chain" "build-rm-cores: ok nv-kernel-gb10.o" && has "$W/out.chain" "build-rm-cores: ok nv-modeset-kernel-aarch64.o" && ok "both objects are reported with their sha256" || bad "objects not reported"

# 2. A stale object of an earlier run is not taken for this one.
mk_work "$W/w2"
mkdir -p "$W/w2/build"
echo stale > "$W/w2/build/nv-kernel-gb10.o"
run stale env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 BRC_NO_GB10=1 sh "$script" "$W/w2"
expect_rc "a stale nv-kernel-gb10.o does not stand in for a missing one" $? 1
has "$W/out.stale" "missing after the build" && ok "stale object: the message says it is missing" || bad "stale object message"

# 3. Negative: a failing step is named, its log tail is shown, and the later steps do not run.
for st in prepare-tree rmcore stubs rmcore-modeset; do
	mk_work "$W/w3$st"
	: > "$BRC_CALLS"
	run "fail-$st" env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 BRC_FAIL=$st sh "$script" "$W/w3$st"
	expect_rc "a failing $st step fails the build" $? 1
	has "$W/out.fail-$st" "step $st failed" && has "$W/out.fail-$st" "boom" && ok "$st: the step is named and its log tail shown" || bad "$st: message"
done
mk_work "$W/w3x"
: > "$BRC_CALLS"
run failfirst env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 BRC_FAIL=prepare-tree sh "$script" "$W/w3x"
[ "$(wc -l < "$BRC_CALLS" | tr -d ' ')" = 1 ] && ok "a failing first step stops the chain" || bad "later steps ran after a failure"

# 4. The shim's first pass: exit 3 everywhere, exit 0 on amd64 only, anything else fails.
mk_work "$W/w4"
run shim3 env BRC_SCRIPTS="$W/steps" BRC_ARCH=amd64 BRC_OBJARCH=amd64 BRC_SHIM_RC=3 sh "$script" "$W/w4"
expect_rc "shim pass 1 exit 3 is allowed on amd64" $? 0
run shim0amd env BRC_SCRIPTS="$W/steps" BRC_ARCH=amd64 BRC_OBJARCH=amd64 BRC_SHIM_RC=0 sh "$script" "$W/w4"
expect_rc "shim pass 1 exit 0 is allowed on amd64" $? 0
has "$W/out.shim0amd" "build-rm-cores: ok nv-modeset-kernel-amd64.o" && ok "amd64 reports nv-modeset-kernel-amd64.o" || bad "amd64 object name"
run shim0arm env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 BRC_SHIM_RC=0 sh "$script" "$W/w4"
expect_rc "shim pass 1 exit 0 is refused on aarch64" $? 1
has "$W/out.shim0arm" "shim pass 1 exited 0" && ok "aarch64 exit 0: the message names the exit" || bad "aarch64 exit 0 message"
run shim1 env BRC_SCRIPTS="$W/steps" BRC_ARCH=amd64 BRC_SHIM_RC=1 sh "$script" "$W/w4"
expect_rc "shim pass 1 exit 1 is refused" $? 1

# 5. Negative: the objects must exist.
mk_work "$W/w5"
run nomodeset env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 BRC_NO_MODESET=1 sh "$script" "$W/w5"
expect_rc "a missing modeset object fails the build" $? 1
has "$W/out.nomodeset" "missing after the build" && ok "missing modeset: the message says so" || bad "missing modeset message"

# A WORK that ends in a slash is the same directory.
mk_work "$W/w7"
run slash env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 sh "$script" "$W/w7/"
expect_rc "a WORK with a trailing slash works" $? 0
run arm64alias env BRC_SCRIPTS="$W/steps" BRC_ARCH=arm64 sh "$script" "$W/w7"
expect_rc "the arm64 name of the architecture is taken as aarch64" $? 0

# 6. Negative: usage, WORK, architecture.
run noargs sh "$script"
expect_rc "no WORK is refused" $? 2
run relwork sh "$script" relative
expect_rc "a relative WORK is refused" $? 2
run dotwork sh "$script" "$W/a/../b"
expect_rc "a WORK with .. is refused" $? 2
run nosources env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 sh "$script" "$W/no-such-work"
expect_rc "a WORK with no sources is refused" $? 1
has "$W/out.nosources" "run scripts/fetch-sources.sh first" && ok "no sources: the message says what to run" || bad "no sources message"
mkdir -p "$W/real"
ln -s "$W/real" "$W/linkwork"
run linkwork env BRC_SCRIPTS="$W/steps" BRC_ARCH=aarch64 sh "$script" "$W/linkwork"
expect_rc "a symlink as WORK is refused" $? 1
mk_work "$W/w6"
run badarch env BRC_SCRIPTS="$W/steps" BRC_ARCH=riscv64 sh "$script" "$W/w6"
expect_rc "an architecture with no RM core build is refused" $? 1

# 7. The Jenkinsfile builds the cores before the suites, in the same stage.
J=$repo/Jenkinsfile
has "$J" 'sh scripts/build-rm-cores.sh "$GB10_WORK"' && ok "Jenkinsfile: the RM cores are built" || bad "Jenkinsfile does not build the RM cores"
has "$J" "sh 'sh tests/build-rm-cores_test.sh'" && ok "Jenkinsfile: this test runs" || bad "Jenkinsfile does not run this test"
grep -E '^[[:space:]]*for f in .*tests/build-rm-cores_test\.sh' "$J" > /dev/null && grep -E '^[[:space:]]*for f in .*scripts/build-rm-cores\.sh' "$J" > /dev/null && ok "Jenkinsfile: the pre-check loop names the script and this test" || bad "Jenkinsfile pre-check loop does not name them"
build_ln=$(grep -nE "^[[:space:]]*sh 'sh scripts/build-rm-cores\.sh " "$J" | sed -n 1p | cut -d: -f1)
suites_ln=$(grep -nE '^[[:space:]]*sh "sh scripts/run-suites\.sh ' "$J" | sed -n 1p | cut -d: -f1)
[ -n "$build_ln" ] && [ -n "$suites_ln" ] && [ "$build_ln" -lt "$suites_ln" ] && ok "Jenkinsfile: the cores are built before the suites run" || bad "Jenkinsfile order: build at $build_ln, suites at $suites_ln"

echo "failures: $FAILS"
exit "$FAILS"
