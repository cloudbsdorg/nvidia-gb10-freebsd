#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 5 of 6: licence
# Sourced by make_contract_test.sh; not a program of its own.
#

# (r) the NVIDIA licence: YES=1 alone stops with the explanation and the
# setting to add; no setting and no terminal stops too; either setting
# accepts and records it; a changed licence asks again; preflight says so
WL=$S/wl
top=NVIDIA-FreeBSD-x86_64-580.178.04
mkdir -p "$S/lt/$top/doc" "$WL/sources"
printf 'NVIDIA Driver License Agreement (test copy)\n' > "$S/lt/$top/doc/license.txt"
tar -cJf "$WL/sources/$top.tar.xz" -C "$S/lt" "$top"
lic() { env MK_WORK="$WL" MK_ACCEPT_NVIDIA_LICENSE=0 MK_ACCEPT_ALL_LICENSES=0 "$@" sh "$repo/scripts/make.sh" _licence < /dev/null; }
lic MK_YES=1 > "$S/r1.out" 2>&1
rc=$?
[ "$rc" = 1 ] && grep -q 'ACCEPT_NVIDIA_LICENSE=1' "$S/r1.out" && grep -q 'YES=1 alone' "$S/r1.out" \
    && [ ! -e "$WL/sources/nvidia-licence.accepted" ] \
    && ok "licence: YES=1 alone stops with the explanation and the setting" || bad "licence YES=1 alone (rc $rc)"
lic > "$S/r2.out" 2>&1
rc=$?
[ "$rc" = 1 ] && grep -q 'ACCEPT_ALL_LICENSES=1' "$S/r2.out" && [ ! -e "$WL/sources/nvidia-licence.accepted" ] \
    && ok "licence: no setting and no terminal stops" || bad "licence no setting (rc $rc)"
MK_WORK=$WL mk preflight --json > "$S/r.json" 2>/dev/null
grep -q '"name": "licence", "state": "missing".*ACCEPT_NVIDIA_LICENSE=1' "$S/r.json" \
    && ok "preflight: licence missing, with the setting to add" || bad "preflight licence missing"
(cd "$repo" && env ACCEPT_NVIDIA_LICENSE=1 make preflight JSON=1 WORK="$WL") > "$S/r-env.json" 2>&1
rc=$?
if [ "$rc" = 1 ] && grep -q '"name": "licence", "state": "missing"' "$S/r-env.json" \
    && [ ! -e "$WL/sources/nvidia-licence.accepted" ]; then
	ok "environment ACCEPT_NVIDIA_LICENSE does not accept the licence"
else
	bad "(y) environment licence acceptance was not ignored (rc $rc)"
fi
lic MK_YES=1 MK_ACCEPT_NVIDIA_LICENSE=1 > "$S/r3.out" 2>&1
rc=$?
[ "$rc" = 0 ] && grep -q 'accepted by ACCEPT_NVIDIA_LICENSE=1' "$WL/sources/nvidia-licence.accepted" \
    && ok "licence: ACCEPT_NVIDIA_LICENSE=1 accepts and records it" || bad "ACCEPT_NVIDIA_LICENSE=1 (rc $rc)"
MK_WORK=$WL mk preflight --json > "$S/r.json" 2>/dev/null
grep -q '"name": "licence", "state": "ok"' "$S/r.json" && ok "preflight: licence ok once accepted" || bad "preflight licence ok"
printf 'a changed term\n' >> "$S/lt/$top/doc/license.txt"
tar -cJf "$WL/sources/$top.tar.xz" -C "$S/lt" "$top"
lic MK_YES=1 > "$S/r4.out" 2>&1
rc=$?
[ "$rc" = 1 ] && ok "licence: a changed licence asks again" || bad "changed licence (rc $rc)"
MK_WORK=$WL mk preflight --json > "$S/r.json" 2>/dev/null
grep -q '"name": "licence", "state": "missing", "available": false, "reason": "the NVIDIA driver licence in the tarball changed' "$S/r.json" \
    && ok "preflight: a changed licence is missing again" || bad "preflight after a licence change"
lic MK_ACCEPT_ALL_LICENSES=1 > "$S/r5.out" 2>&1
rc=$?
[ "$rc" = 0 ] && grep -q 'accepted by ACCEPT_ALL_LICENSES=1' "$WL/sources/nvidia-licence.accepted" \
    && ok "licence: ACCEPT_ALL_LICENSES=1 accepts it" || bad "ACCEPT_ALL_LICENSES=1 (rc $rc)"
(cd "$repo" && make -s help) | grep -q 'ACCEPT_NVIDIA_LICENSE=1' && ok "help lists the licence settings" || bad "help: licence settings"

# (s) someone else's drm.ko in /boot/modules: install leaves drm.ko and
# dmabuf.ko out and does not touch the foreign one
D5=$S/dest5
mkdir -p "$D5/boot/modules"
printf 'foreign drm\n' > "$D5/boot/modules/drm.ko"
plant_packaged_drm "$D5"
inst "$D5" "$S/s.out"
rc=$?
M5=$D5/var/db/nvidia-gb10-freebsd/installed.manifest
if [ "$rc" = 0 ] && [ "$(cat "$D5/boot/modules/drm.ko")" = "foreign drm" ] && ! grep -q '^/boot/modules/drm.ko ' "$M5" \
    && ! grep -q '^/boot/modules/dmabuf.ko ' "$M5" && grep -q '^/boot/modules/nvidia-drm.ko ' "$M5"; then
	ok "a foreign drm.ko is kept and ours is not installed"
else
	bad "foreign drm.ko (rc $rc): $(tail -n 2 "$S/s.out")"
fi
deinst "$D5" "$S/s2.out"
[ "$(cat "$D5/boot/modules/drm.ko")" = "foreign drm" ] && ok "deinstall keeps the foreign drm.ko" || bad "deinstall removed the foreign drm.ko"

# (t) a manifest at the old place (commit 23c18da: PREFIX/share) is moved,
# and deinstall still removes everything
D6=$S/dest6
mkdir -p "$D6/boot/modules" "$D6/usr/local/etc" "$D6/etc"
plant_packaged_drm "$D6"
snap "$D6" > "$S/t.before"
inst "$D6" "$S/t1.out" || bad "(t) install: $(tail -n 2 "$S/t1.out")"
mkdir -p "$D6/usr/local/share/nvidia-gb10-freebsd"
awk '$1 == "/var/db/nvidia-gb10-freebsd/installed.manifest" { $1 = "/usr/local/share/nvidia-gb10-freebsd/installed.manifest" }
    $1 != "/var/db/nvidia-gb10-freebsd" && $1 != "/var/db" && $1 != "/var" { print }' \
    "$D6/var/db/nvidia-gb10-freebsd/installed.manifest" > "$D6/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
printf '/usr/local/share/nvidia-gb10-freebsd dir\n/var dir\n/var/db dir\n' >> "$D6/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
chmod u+w "$D6/var/db/nvidia-gb10-freebsd/installed.manifest"
rm -f "$D6/var/db/nvidia-gb10-freebsd/installed.manifest"
deinst "$D6" "$S/t2.out"
rc=$?
snap "$D6" > "$S/t.after"
[ "$rc" = 0 ] && cmp -s "$S/t.before" "$S/t.after" && grep -q 'moved the manifest of an earlier install' "$S/t2.out" \
    && ok "a manifest at the old place is moved and deinstall removes everything" \
    || bad "(t) rc $rc: $(diff "$S/t.before" "$S/t.after" | head -4 | tr '\n' ' ')"

# (t) neither a dangling destination symlink nor a symlinked var/db may
# redirect the migration's write outside the DESTDIR
mkdir -p "$S/outside"
D6A=$S/dest6-dangling
mkdir -p "$D6A/usr/local/share/nvidia-gb10-freebsd" "$D6A/var/db/nvidia-gb10-freebsd"
: > "$D6A/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
ln -s "$S/outside/x" "$D6A/var/db/nvidia-gb10-freebsd/installed.manifest"
deinst "$D6A" "$S/t-dangling.out"
D6B=$S/dest6-parent
mkdir -p "$D6B/usr/local/share/nvidia-gb10-freebsd" "$D6B/var"
: > "$D6B/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
ln -s "$S/outside" "$D6B/var/db"
deinst "$D6B" "$S/t-parent.out"
if [ ! -e "$S/outside/x" ] && [ ! -e "$S/outside/nvidia-gb10-freebsd/installed.manifest" ]; then
	ok "migration never writes through a dangling manifest or state-parent symlink"
else
	bad "(t) migration followed a symlink: $(find "$S/outside" -maxdepth 3 -print | sed "s|$S/||g" | tr '\n' ' ')"
fi

# (t) a migration refused for an unsafe destination is a deinstall error,
# not a successful deinstall that leaves the real old manifest behind
D6C=$S/dest6-refused
mkdir -p "$D6C/usr/local/share/nvidia-gb10-freebsd" "$D6C/var"
: > "$D6C/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
ln -s "$S/outside" "$D6C/var/db"
deinst "$D6C" "$S/t-refused.out"
rc=$?
if [ "$rc" = 1 ] && grep -q 'remove the planted file or check its owner' "$S/t-refused.out"; then
	ok "deinstall fails with an actionable error when migration is refused"
else
	bad "(t) refused migration returned rc $rc: $(tail -n 3 "$S/t-refused.out" | tr '\n' ' ')"
fi

# (v) a user-planted path in an old-place manifest is neither migrated nor
# removed by deinstall
D7=$S/dest7
mkdir -p "$D7/etc" "$D7/usr/local/share/nvidia-gb10-freebsd"
printf 'x\n' > "$D7/etc/keep"
printf '/etc/keep 444 %s %s\n' "$me" "$(sha256 -q "$D7/etc/keep")" \
    > "$D7/usr/local/share/nvidia-gb10-freebsd/installed.manifest"
deinst "$D7" "$S/v.out"
rc=$?
if [ -f "$D7/etc/keep" ] && [ "$(cat "$D7/etc/keep")" = x ] \
    && grep -q 'refusing manifest path /etc/keep' "$S/v.out"; then
	ok "deinstall refuses an arbitrary path from a migrated manifest"
else
	bad "(v) arbitrary manifest path (rc $rc): $(tail -n 3 "$S/v.out")"
fi

# (u) every module of the module table is a path install may write.  The
# DRM modules are not ours on amd64, so they are not in the table we
# expect to find installed.
if [ "$drm_ours" = yes ]; then
	modlist=$mods
else
	modlist=$(printf '%s\n' $mods | grep -E -v '(^|/)drm\.ko$|(^|/)dmabuf\.ko$')
fi
bad_paths=$(printf '%s\n' $modlist | sed 's|.*/|/boot/modules/|' | while read -r pth; do
	grep -q "^$pth " "$S/q.manifest" || echo "$pth"
done)
[ -z "$bad_paths" ] && ok "every module of the module table is installed" || bad "not installed: $bad_paths"

# (q) the expected manifest in the repository is what install writes
# (owners as a root install sets them)
awk '$1 ~ /^@/ || $2 == "dir" || $1 ~ /installed\.manifest$/ { next } { if ($2 == "link") print $1, "link", $4; else print $1, $2, "root:wheel" }' \
    "$S/q.manifest" 2>/dev/null | sort > "$S/q.got"
# The manifest of this architecture: the common file, plus the arm64-only
# file on arm64.
{
	grep -v '^#' "$repo/tests/install-e2e/expected.manifest" | awk 'NF'
	case $(uname -m) in
	arm64|aarch64)
		grep -v '^#' "$repo/tests/install-e2e/expected.manifest.arm64" | awk 'NF'
		;;
	esac
} | sort > "$S/q.want.all"
if [ "$drm_ours" = yes ]; then
	cp "$S/q.want.all" "$S/q.want"
else
	# on amd64 the DRM modules come from FreeBSD's drm-kmod packages:
	# this repository does not install them, so the expected list drops
	# them (the file itself is not ours to edit here)
	awk '$1 != "/boot/modules/drm.ko" && $1 != "/boot/modules/dmabuf.ko"' "$S/q.want.all" > "$S/q.want"
fi
[ -s "$S/q.got" ] && cmp -s "$S/q.got" "$S/q.want" && ok "tests/install-e2e/expected.manifest matches what install writes" \
    || bad "expected.manifest differs: $(diff "$S/q.want" "$S/q.got" | head -4 | tr '\n' ' ')"
# The arm64-only module is in the arm64 file and in no other file, so the
# manifest of another architecture does not ask for a module that is not
# installed there.
if [ "$(uname -m)" = arm64 ] || [ "$(uname -m)" = aarch64 ]; then
	grep -q '^/boot/modules/gb10smmu.ko ' "$repo/tests/install-e2e/expected.manifest.arm64" \
	    && ok "the arm64-only module is in the arm64 manifest" \
	    || bad "the arm64-only module is not in the arm64 manifest"
else
	grep -q 'gb10smmu.ko' "$repo/tests/install-e2e/expected.manifest" \
	    && bad "the common manifest asks for the arm64-only module" \
	    || ok "the common manifest does not ask for the arm64-only module"
fi

