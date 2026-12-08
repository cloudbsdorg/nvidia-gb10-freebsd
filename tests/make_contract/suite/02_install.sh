#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 2 of 6: install
# Sourced by make_contract_test.sh; not a program of its own.
#

# A planted build: every module make.sh installs, libnvrm and nvrm-info, as
# plain files, and a build stamp that matches so install does not rebuild.
# The cached source inputs satisfy install-prereqs without a network.
T=$W/build/tree
mods=$(mk _module-list)
[ "$(printf '%s\n' "$mods" | wc -l | tr -d ' ')" -ge 6 ] || bad "module list: $mods"
for ko in $mods; do
	mkdir -p "$T/$(dirname "$ko")"
	printf 'planted %s\n' "$ko" > "$T/$ko"
done
L=$W/build/libnvrm-obj
mkdir -p "$L/lib" "$L/info" "$L/gpusmi"
printf 'so\n' > "$L/lib/libnvrm.so.1"
printf 'a\n' > "$L/lib/libnvrm.a"
printf 'prog\n' > "$L/info/nvrm-info"
printf 'prog\n' > "$L/gpusmi/gpu-smi"
printf 'drm\n' > "$W/build/drm.ko"
printf 'dmabuf\n' > "$W/build/dmabuf.ko"
# Our own module: the install writes it on arm64, and it refuses to
# install a build that has not produced it.
printf 'gb10smmu\n' > "$W/build/gb10smmu.ko"
printf 'vt_share\n' > "$W/build/vt_share.ko"
printf 'nvidia_console\n' > "$W/build/nvidia_console.ko"
mkdir -p "$W/sources/$top/doc" "$W/sources/open-gpu-kernel-modules-$ogkm_tag/.git" \
    "$W/src/sys/sys" "$W/src/include" "$S/drm-kmod"
printf 'NVIDIA Driver License Agreement (test copy)\n' > "$W/sources/$top/doc/license.txt"
tar -cJf "$W/sources/$top.tar.xz" -C "$W/sources" "$top"
printf 'X=1\n' > "$S/drm-kmod/linuxkpi_version.mk"
printf '#define __FreeBSD_version %s\n' "$(sysctl -n kern.osreldate)" > "$W/src/sys/sys/param.h"
MK_WORK=$W mk _build-stamp > "$W/build/stamp"
D=$S/dest
mkdir -p "$D/boot/modules" "$D/usr/local/etc" "$D/etc"
# the packaged DRM modules are there before the snapshot: the install
# must keep them, the manifest must not claim them and the deinstall
# must leave them alone
plant_packaged_drm "$D"
snap() { (cd "$1" && find . | sort); }
snap "$D" > "$S/before.list"

# (c) a user-owned DESTDIR is itself the confirmation; no YES or terminal is
# needed.  Use a separate destination so (d) still tests a first install.
DC=$S/dest-no-yes
mkdir -p "$DC/boot/modules" "$DC/usr/local/etc" "$DC/etc"
plant_packaged_drm "$DC"
(MK_WORK=$W MK_DESTDIR=$DC MK_YES=0 mk install < /dev/null) > "$S/c.out" 2>&1
rc=$?
if [ "$rc" = 0 ] && [ -f "$DC/boot/modules/nvidia.ko" ] \
    && [ -f "$DC/var/db/nvidia-gb10-freebsd/installed.manifest" ] \
    && ! grep -q 'no terminal to ask' "$S/c.out"; then
	ok "install into a user DESTDIR needs neither YES nor a terminal"
else
	bad "install without YES (rc $rc): $(tail -n 3 "$S/c.out")"
fi

inst() { MK_WORK=$W MK_DESTDIR=$1 MK_YES=1 mk install > "$2" 2>&1 < /dev/null; }
deinst() { MK_WORK=$W MK_DESTDIR=$1 MK_YES=1 mk deinstall > "$2" 2>&1 < /dev/null; }

# check_manifest MANIFEST ROOT: each file line's mode, owner and sha256
# match ROOT; prints one line per mismatch
check_manifest() {
	awk '$1 !~ /^@/ && $2 != "dir" && $2 != "link"' "$1" | while read -r p m o h; do
		[ -f "$2$p" ] || { echo "missing $p"; continue; }
		[ "$(stat -f '%Lp' "$2$p")" = "$m" ] || echo "mode $p"
		[ "$(stat -f '%Su:%Sg' "$2$p")" = "$o" ] || echo "owner $p"
		[ "$h" = - ] || [ "$(sha256 -q "$2$p")" = "$h" ] || echo "sha256 $p"
	done
}

# (d) YES=1 install into DESTDIR
inst "$D" "$S/d.out"
rc=$?
M=$D/var/db/nvidia-gb10-freebsd/installed.manifest
cp "$M" "$S/q.manifest" 2>/dev/null
if [ "$rc" = 0 ] && [ -f "$M" ]; then
	errs=$(check_manifest "$M" "$D")
	[ -z "$errs" ] && ok "install: manifest modes, owners and sha256 match" || bad "install manifest: $errs"
	for want in "/usr/local/etc/rc.d/nvidia_linux 555 $me" \
	    "/usr/local/share/man/man4/nvidia.4 444 $me" "/usr/local/lib/libnvrm.so.1 444 $me" \
	    "/usr/local/sbin/nvrm-info 555 $me" "/usr/local/share/man/man8/nvrm-info.8 444 $me" \
	    "/usr/local/sbin/gpu-smi 555 $me" "/usr/local/share/man/man8/gpu-smi.8 444 $me" \
	    "/usr/local/share/nvrm/schema/gpu-smi-v1.schema.json 444 $me" \
	    "/usr/local/lib/libnvrm.so link -> libnvrm.so.1" "/usr/local/share/man/man3/nvrm_enumerate.3 link -> nvrm.3" \
	    "/usr/local/etc/devd/nvidia_gb10.conf 444 $me" \
	    "/usr/local/share/licenses/nvidia-gb10-freebsd/NVIDIA-LICENSE 444 $me" \
	    "/var/db/nvidia-gb10-freebsd dir" "/usr/local/include/nvrm dir" "/usr/local/etc/rc.d dir"; do
		grep -q "^$want" "$M" || bad "manifest lacks: $want"
	done
	# the DRM modules are ours on aarch64 and FreeBSD's on amd64
	if [ "$drm_ours" = yes ]; then
		for want in "/boot/modules/drm.ko 555 $me" "/boot/modules/dmabuf.ko 555 $me"; do
			grep -q "^$want" "$M" || bad "manifest lacks: $want"
		done
	else
		if grep -q '^/boot/modules/drm.ko ' "$M"; then
			bad "manifest claims drm.ko, which comes from drm-kmod on $arch"
		fi
		if grep -q '^/boot/modules/dmabuf.ko ' "$M"; then
			bad "manifest claims dmabuf.ko, which comes from drm-kmod on $arch"
		fi
	fi
	grep -q '^/boot/modules dir' "$M" && bad "manifest claims /boot/modules, which existed before"
	got=$(awk '$1 ~ /^\/boot\/modules\// { sub(/.*\//, "", $1); print $1 }' "$M" | sort)
	# The modules we install: the NVIDIA ones, the DRM modules of ours
	# (drm.ko and dmabuf.ko, only where drm_ours says so) and ours
	# (gb10smmu.ko, arm64 only).
	if [ "$drm_ours" = yes ]; then
		want=$(printf '%s\n' $mods drm.ko dmabuf.ko | sed 's|.*/||' | sort)
	else
		want=$(printf '%s\n' $mods | sed 's|.*/||' | grep -E -v '(^|/)drm\.ko$|(^|/)dmabuf\.ko$' | sort)
	fi
	case $(uname -m) in
	arm64|aarch64) want=$(printf '%s\n%s\n' "$want" gb10smmu.ko | sort) ;;
	esac
	[ "$got" = "$want" ] && ok "install: the modules are the module list" || bad "modules: $got"
	if [ "$drm_ours" = no ]; then
		# the packaged DRM modules stay as they are and are not ours
		if [ -f "$D/boot/modules/drm.ko" ] && [ -f "$D/boot/modules/dmabuf.ko" ] \
		    && [ "$(cat "$D/boot/modules/drm.ko")" = "packaged drm" ] \
		    && [ "$(cat "$D/boot/modules/dmabuf.ko")" = "packaged dmabuf" ] \
		    && ! grep -q '^/boot/modules/drm.ko ' "$M" \
		    && ! grep -q '^/boot/modules/dmabuf.ko ' "$M"; then
			ok "the packaged drm.ko and dmabuf.ko are kept and are not in the manifest"
		else
			bad "the packaged DRM modules were replaced or claimed by the install"
		fi
	fi
	n=$(awk '$2 ~ /^[0-7]+$/' "$M" | wc -l | tr -d ' ')
	ns=$(find "$W/stage" -type f | wc -l | tr -d ' ')
	[ "$n" = $((ns + 1)) ] && ok "install: $n files (the stage and the manifest)" || bad "install: $n files, stage $ns"
else
	bad "install YES=1 (rc $rc): $(tail -n 3 "$S/d.out")"
fi

# (d2) amd64: the DRM modules come from FreeBSD's drm-kmod packages, so
# this repository does not build or install them there.  The test hook
# GB10_TEST_ARCH asks the scripts what they do on amd64: the install must
# leave the packaged modules alone and must not claim them.
D8=$S/dest-amd64
mkdir -p "$D8/boot/modules" "$D8/usr/local/etc" "$D8/etc"
for _m in drm dmabuf; do
	printf 'packaged %s\n' "$_m" > "$D8/boot/modules/$_m.ko"
	chmod 555 "$D8/boot/modules/$_m.ko"
done
GB10_TEST_ARCH=amd64
export GB10_TEST_ARCH
rc=0
inst "$D8" "$S/d8.out" || rc=$?
unset GB10_TEST_ARCH
M8=$D8/var/db/nvidia-gb10-freebsd/installed.manifest
if [ "$rc" -eq 0 ] && [ -f "$M8" ]; then
	if grep -q '^/boot/modules/drm.ko ' "$M8" || grep -q '^/boot/modules/dmabuf.ko ' "$M8"; then
		bad "amd64: the manifest claims the DRM modules of FreeBSD's packages"
	else
		ok "amd64: the manifest does not claim the DRM modules of FreeBSD's packages"
	fi
	if [ -f "$D8/boot/modules/drm.ko" ] && [ "$(cat "$D8/boot/modules/drm.ko")" = "packaged drm" ] \
	    && [ -f "$D8/boot/modules/dmabuf.ko" ] && [ "$(cat "$D8/boot/modules/dmabuf.ko")" = "packaged dmabuf" ]; then
		ok "amd64: the packaged DRM modules are kept"
	else
		bad "amd64: the packaged DRM modules were replaced"
	fi
	GB10_TEST_ARCH=amd64
	export GB10_TEST_ARCH
	_amdl=$(mk _install-module-list)
	unset GB10_TEST_ARCH
	if printf '%s\n' "$_amdl" | grep -qE '/boot/modules/(drm|dmabuf)\.ko'; then
		bad "amd64: the install module list names the DRM modules of FreeBSD's packages"
	else
		ok "amd64: the install module list does not name the DRM modules"
	fi
else
	bad "amd64: install (rc $rc): $(tail -n 3 "$S/d8.out")"
fi

# (y) environment DESTDIR and PREFIX must survive make.  Before the fix,
# avoid the live root install that the discarded DESTDIR would request.
D9=$S/dest9
mkdir -p "$D9/boot/modules" "$D9/etc"
plant_packaged_drm "$D9"
if [ "$(cd "$repo" && env DESTDIR="$D9" make -V DESTDIR)" = "$D9" ] \
    && [ "$(cd "$repo" && env PREFIX=/opt/gb10 make -V PREFIX)" = /opt/gb10 ]; then
	(cd "$repo" && env DESTDIR="$D9" PREFIX=/opt/gb10 make install YES=1 ACCEPT_NVIDIA_LICENSE=1 \
	    WORK="$W" SYSDIR="$W/src/sys" BSDSRCTOP="$W/src" DRMKMODDIR="$S/drm-kmod") > "$S/y.out" 2>&1 < /dev/null
	rc=$?
	if [ "$rc" = 0 ] && [ -f "$D9/opt/gb10/etc/rc.d/nvidia_linux" ] \
	    && [ -f "$D9/var/db/nvidia-gb10-freebsd/installed.manifest" ] \
	    && [ ! -e "$D9/usr/local/etc/rc.d/nvidia_linux" ]; then
		ok "environment DESTDIR and PREFIX select the install root"
	else
		bad "(y) environment install (rc $rc): $(tail -n 3 "$S/y.out")"
	fi
else
	bad "(y) make discards environment DESTDIR or PREFIX; live install not attempted"
fi

# (z) PREFIX belongs to the install, not to the later deinstall command.
# A different PREFIX cannot reinstall over a manifest; deinstall still
# removes every file by using the prefix recorded at install time.
D10=$S/dest10
mkdir -p "$D10/boot/modules" "$D10/usr/local/etc" "$D10/etc"
plant_packaged_drm "$D10"
inst "$D10" "$S/z1.out"
rc1=$?
M10=$D10/var/db/nvidia-gb10-freebsd/installed.manifest
grep -q '^@prefix /usr/local$' "$M10"
pfxrc=$?
env MK_WORK="$W" MK_DESTDIR="$D10" MK_YES=1 MK_PREFIX=/opt \
    MK_SYSDIR="$W/src/sys" MK_BSDSRCTOP="$W/src" MK_DRMKMODDIR="$S/drm-kmod" \
    MK_ACCEPT_NVIDIA_LICENSE=1 \
    sh "$repo/scripts/make.sh" install > "$S/z2.out" 2>&1 < /dev/null
rc2=$?
env MK_WORK="$W" MK_DESTDIR="$D10" MK_YES=1 MK_PREFIX=/opt \
    sh "$repo/scripts/make.sh" deinstall > "$S/z3.out" 2>&1 < /dev/null
rc3=$?
if [ "$rc1" = 0 ] && [ "$pfxrc" = 0 ] \
    && [ "$rc2" != 0 ] && grep -q 'make deinstall PREFIX=/usr/local first' "$S/z2.out" \
    && [ "$rc3" = 0 ] && [ ! -e "$D10/usr/local/etc/rc.d/nvidia_linux" ] \
    && [ ! -e "$D10/boot/modules/nvidia.ko" ] && [ ! -e "$M10" ] && [ ! -e "$D10/opt" ]; then
	ok "recorded PREFIX rejects a reinstall mismatch and survives a deinstall mismatch"
else
	bad "(z) PREFIX mismatch (rc $rc1 $rc2 $rc3): $(tail -n 3 "$S/z3.out" | sed "s|$S|SCRATCH|g" | tr '\n' ' ')"
fi

