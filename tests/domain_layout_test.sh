#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# domain_layout_test.sh - the layout rule of driver/: the framework and the
# NVIDIA-wide domains (driver/core) never include or name anything of a
# platform (driver/platform), and no path of the old layout (src/gb10-*,
# src/nvidia-drm-render, a top-level devd/) is left anywhere.
#
# Cases:
#   (a) no file under driver/core includes a header that exists only under
#       driver/platform
#   (b) no file under driver/core names a driver/platform path
#   (c) no test builds a driver/core file with an -I into driver/platform
#   (d) the old layout is gone: no src/ or devd/ directory with our files,
#       and no tracked text names a path of it
#   (e) planted violations are caught (a core file that includes a platform
#       header, a text that names an old path)
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
REPO=${DOMAIN_LAYOUT_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd -P)}
FAILED=0
ok() { printf 'ok   %s\n' "$*"; }
fail() { printf 'FAIL %s\n' "$*"; FAILED=1; }

# core_platform_includes <repo>: print the core files that include a header
# found only under driver/platform.
core_platform_includes() {
	_r=$1
	[ -d "$_r/driver/core" ] || return 0
	find "$_r/driver/core" -type f \( -name '*.c' -o -name '*.h' \) | while read -r _f; do
		sed -n 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*"\([^"]*\)".*/\1/p' "$_f" |
		while read -r _inc; do
			_base=$(basename "$_inc")
			if [ -z "$(find "$_r/driver/core" -type f -name "$_base" | head -1)" ] &&
			    [ -n "$(find "$_r/driver/platform" -type f -name "$_base" 2>/dev/null | head -1)" ]; then
				printf '%s includes %s\n' "${_f#$_r/}" "$_inc"
			fi
		done
	done
}

# old_paths <repo>: print every file of the tree (not the build output, scratch and baseline) that names a path of the old layout.
old_paths() {
	_r=$1
	(cd "$_r" && find . \( -path ./.git -o -path ./work -o -path ./tmp -o -path ./mesa -o -path ./baseline \) -prune -o -type f -print |
	    grep -v -e '^\./JOURNAL\.md$' -e '^\./tests/domain_layout_test\.sh$' -e '^\./tests/data/' |
	    xargs grep -nE 'src/gb10-|src/nvidia-drm-render|src/nvidia-drm-seat|(^|[^a-z/_])devd/nvidia_gb10|gb10_memattr|gb10_(bar|ram)_memattr|GB10_(ATTR|CACHING|RANGE|MAP)_|gb10_pageimport|gb10_pi_|GB10_PI_|platform/nvidia/gb10/memattr' 2>/dev/null)
}

_out=$(core_platform_includes "$REPO")
if [ -z "$_out" ]; then
	ok "(a) driver/core includes nothing that exists only under driver/platform"
else
	fail "(a) core includes a platform header (move the shared declaration to a core header): $_out"
fi

_out=$(find "$REPO/driver/core" -type f -print0 | xargs -0 grep -nE 'driver/platform|altra_|[Aa]mpere Altra' 2>/dev/null)
if [ -z "$_out" ]; then
	ok "(b) driver/core names no driver/platform path and no platform symbol"
else
	fail "(b) core names a platform path or symbol (pass the platform value in as a parameter): $_out"
fi

# Every test script, except the ones that build a core file together with a
# platform file on purpose.  The patched OS layer files of patches/ are
# platform-aware by nature (they carry the platform quirks) and are exempt.
_out=$(grep -nE -- '-I[ ]*"?[^ ]*driver/platform' "$REPO"/tests/*.sh |
    grep -v -e 'tests/memattr_policy_test\.sh' -e 'tests/domain_layout_test\.sh' \
    -e 'tests/gb10smmu_' -e 'tests/stubs_test\.sh' -e 'tests/devd_rule_test\.sh')
if [ -z "$_out" ]; then
	ok "(c) no test other than the platform ones builds with an -I into driver/platform"
else
	fail "(c) core test with -I into platform: $_out"
fi

_left=$(find "$REPO/src" "$REPO/devd" -maxdepth 1 \( -name "gb10-*" -o -name nvidia-drm-render -o -name nvidia-drm-seat -o -name devd \) 2>/dev/null; [ -e "$REPO/devd" ] && echo "$REPO/devd")
if [ -z "$_left" ]; then
	ok "(d) no src/gb10-*, src/nvidia-drm-render, src/nvidia-drm-seat or devd/ directory"
else
	fail "(d) an src/gb10-*, src/nvidia-drm-render, src/nvidia-drm-seat or devd/ directory still exists"
fi
_out=$(old_paths "$REPO")
if [ -z "$_out" ]; then
	ok "(d) no text names src/gb10-*, src/nvidia-drm-render or devd/nvidia_gb10"
else
	fail "(d) old path or name used (use driver/core, driver/platform, nv_memattr_, nvpi_): $_out"
fi

# (f) one registration point and one make.sh line per platform: make.sh
# registers each platform once and names none of its modules, and every
# platform.sh defines the five hooks make.sh calls.
for _pf in "$REPO"/driver/platform/*/*/platform.sh; do
	[ -f "$_pf" ] || continue
	_pd=$(dirname "$_pf"); _pname=$(basename "$_pd")
	_n=$(grep -c "^register_platform $_pname driver/platform/.*/$_pname\$" "$REPO/scripts/make.sh")
	_miss=
	for _h in loader modules build built stage; do
		grep -q "^${_pname}_platform_${_h}()" "$_pf" || _miss="$_miss $_h"
	done
	if [ "$_n" = 1 ] && [ -z "$_miss" ]; then
		ok "(f) platform $_pname: one register_platform line in make.sh, hooks defined"
	else
		fail "(f) platform $_pname: $_n register_platform lines (want 1), hooks missing:$_miss (add them to platform.sh)"
	fi
done
_out=$(grep -v '^[[:space:]]*#' "$REPO/scripts/make.sh" | grep -nE 'gb10smmu_|gb10smmu\.ko|build-gb10smmu|GB10_PCI')
if [ -z "$_out" ]; then
	ok "(f) scripts/make.sh names no module or probe of a platform outside its register line"
else
	fail "(f) make.sh names a platform module (move it to the platform.sh): $_out"
fi

# (e) plants
P=$(mktemp -d "${TMPDIR:-/var/tmp}/domain-layout.XXXXXXXX") || exit 2
trap 'rm -rf "$P"' EXIT
mkdir -p "$P/driver/core/x" "$P/driver/platform/p/y"
printf '#define PLATFORM_ONLY 1\n' > "$P/driver/platform/p/y/plat_only.h"
printf '#include "plat_only.h"\n' > "$P/driver/core/x/core.c"
if [ -n "$(core_platform_includes "$P")" ]; then
	ok "(e) a core file including a platform header is caught"
else
	fail "(e) the planted core -> platform include was not caught"
fi
printf '#include "core.h"\n' > "$P/driver/core/x/core.c"
printf '/* x */\n' > "$P/driver/core/x/core.h"
if [ -z "$(core_platform_includes "$P")" ]; then
	ok "(e) a core file including a core header is accepted"
else
	fail "(e) a core -> core include was refused"
fi
printf 'see src/gb10-smmu/x.c\n' > "$P/notes.txt"
if [ -n "$(old_paths "$P")" ]; then
	ok "(e) a text naming an old path is caught"
else
	fail "(e) the planted old path was not caught"
fi

mkdir -p "$P/tests" "$P/docs/tmp"
printf 'cc -I"$REPO/driver/platform/x" -c y.c\n' > "$P/tests/t_test.sh"
if [ -n "$(grep -nE -- '-I[ ]*"?[^ ]*driver/platform' "$P"/tests/*.sh)" ]; then
	ok "(e) a test with an -I into driver/platform is caught"
else
	fail "(e) the planted -I into driver/platform was not caught"
fi
printf 'see src/gb10-smmu/x.c\n' > "$P/docs/tmp/n.txt"
rm -f "$P/notes.txt"
if [ -n "$(old_paths "$P")" ]; then
	ok "(e) an old path in a nested tmp directory is caught"
else
	fail "(e) the old path in docs/tmp was not caught"
fi
printf '/* altra_mcfg_is_altra() */\n' > "$P/driver/core/x/core.h"
if [ -n "$(find "$P/driver/core" -type f -print0 | xargs -0 grep -nE 'driver/platform|altra_|[Aa]mpere Altra')" ]; then
	ok "(e) a platform symbol in a core file is caught"
else
	fail "(e) the planted platform symbol was not caught"
fi

[ "$FAILED" -eq 0 ] || exit 1
echo "domain_layout_test.sh: PASS"
