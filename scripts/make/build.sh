#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build.sh - the modules, drm.ko and dmabuf.ko, libnvrm and nvrm-info, each one LLD linked and proved.

# --- build ----------------------------------------------------------------

LOGDIR=
step() {
	_label=$1
	shift
	_log=$LOGDIR/$_label.log
	note "build: $_label"
	_rc=0
	"$@" > "$_log" 2>&1 || _rc=$?
	[ "$_rc" = 0 ] && return 0
	tail -n 20 "$_log" >&2
	die "build step $_label failed (rc $_rc); log $_log"
}

# Modules: "label|tree path" in load order.  The build loop, the install
# list and the checks all read this one table.
module_table() {
	printf '%s\n' "firmware|firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko" \
	    "nvidia|nvidia/nvidia.ko" "nvidia-modeset|nvidia-modeset/nvidia-modeset.ko" \
	    "nvidia-drm|nvidia-drm/nvidia-drm.ko" "nvidia-linux|nvidia-linux/nvidia_linux.ko" \
	    "nvidia-modeset-linux|nvidia-modeset-linux/nvidia_modeset_linux.ko"
}

module_list() {
	module_table | cut -d '|' -f 2
}

# The platforms this repository knows.  A platform is a directory under
# driver/platform/<vendor>/<product>/ with a platform.sh that defines the
# hooks <name>_platform_loader, _modules, _build, _built and _stage (see
# the one of the GB10); this is the only place make.sh names a platform,
# and a new platform adds one register_platform line here.
PLATFORMS=
register_platform() {	# register_platform NAME DIR-OF-PLATFORM.SH
	. "$repo/$2/platform.sh"
	PLATFORMS="$PLATFORMS $1"
}

# Every module this repository installs, by the path it is installed at:
# the ones out of the NVIDIA tree, ours (gb10smmu.ko, arm64 only), and the
# DRM modules of ours (drm.ko and dmabuf.ko) when no other drm.ko is
# installed.  The install list, the staged file list, the manifest and the
# deinstall all read this one list.
install_module_list() {
	module_list | sed 's|.*/|/boot/modules/|'
	if drm_wanted; then
		printf '%s\n' "/boot/modules/drm.ko" "/boot/modules/dmabuf.ko"
	fi
	for _pl in $PLATFORMS; do ${_pl}_platform_modules; done
}

# drm_wanted: build and install our drm.ko and dmabuf.ko unless someone
# else's drm.ko is installed.  On amd64 we never build them: FreeBSD's
# drm-kmod packages provide the DRM module there.
drm_wanted() {
	drm_buildable || return 1
	! foreign_drm "${DESTDIR:-}"
}

# drm_buildable: does this architecture build our DRM modules?  The answer
# is the architecture alone.  Whether another drm.ko sits in the
# destination is known at install time and can differ from the build
# (a build for one DESTDIR, an install into another), so the build does
# not ask: it builds the modules wherever they are ours to build, and
# drm_wanted decides at install time whether they are installed.
drm_buildable() {
	[ "$(hookarch)" != amd64 ]
}

# lld_fix: the fix for a module the linker check refuses.  Every refusal
# names it: "not linked by LLD" on its own is a dead end, and the person
# who reads it has to know what to do next.
lld_fix() {
	printf '%s' "rebuild the module with the base toolchain: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again"
}

# lld_linker: the absolute path of the linker this build links modules
# with, when that linker is LLD.  The base kernel build links a module
# with "ld" from PATH, so that is what is resolved, and the path is made
# absolute: the record below then names the linker that ran, not the one
# PATH happened to name.  A linker that does not report LLD is refused: a
# module linked by GNU ld does not load on FreeBSD 16.  The reason goes to
# stderr and the path to stdout, so a caller can say what was wrong.
lld_linker() {
	_llk=$(command -v ld 2>/dev/null || true)
	if [ -z "$_llk" ]; then
		printf '%s\n' "ld is not on PATH" >&2
		return 1
	fi
	case $_llk in
	/*) ;;
	*)
		printf '%s\n' "the linker $_llk is not an absolute path" >&2
		return 1
		;;
	esac
	if ! "$_llk" --version 2>/dev/null | head -n 1 | grep -q LLD; then
		printf '%s\n' "$_llk is not LLD: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again" >&2
		return 1
	fi
	printf '%s\n' "$_llk"
}

# lld_record FILE: record that the linker this build links with linked
# FILE.  One line per artifact: the sha256 of the artifact and the
# absolute path of the linker that linked it.  The record is what ties an
# artifact to the linker that produced it, so a check never has to guess
# from the host what linked one file, and an artifact that this build did
# not link has no record.
#
# The linker is the one the build pinned before it linked anything (see
# do_build): the record names the linker that ran, not the one that happens
# to be on PATH when the record is written.
lld_record() {
	_lr_f=$1
	[ -n "${lld_provenance:-}" ] || die "the build has nowhere to record what linked $_lr_f"
	_lr_l=${lld_linker_path:-}
	[ -n "$_lr_l" ] || die "the build did not pin a linker for the module link: the linker has to be resolved before anything is linked (put /usr/bin ahead of /usr/local/bin in PATH, the base ld.lld is required) and run make build again"
	_lr_h=$(sha256 -q "$_lr_f") || die "cannot read $_lr_f"
	printf '%s %s\n' "$_lr_h" "$_lr_l" >> "$lld_provenance"
}

# lld_elf_kind ARCH: the readelf -h kind of a module built for ARCH.  The
# ELF type of a kernel module differs by architecture: amd64 modules are
# relocatable objects (ET_REL), arm64 modules are shared objects (ET_DYN; the
# stock /boot/kernel/zfs.ko on arm64 is one).  Any other architecture keeps
# the relocatable kind, as before.
lld_elf_kind() {
	_lek_rel='Relocatable file'
	_lek_dyn='Shared object file'
	case $1 in
	amd64 | x86_64) printf '%s' "$_lek_rel" ;;
	aarch64 | arm64) printf '%s' "$_lek_dyn" ;;
	*) printf '%s' "$_lek_rel" ;;
	esac
}

# lld_check FILE [ARCH]: fail the build unless FILE is a module LLD linked.
# FILE must be a readable ELF module of the kind ARCH uses (default: the
# build's architecture, lld_elf_kind) and its .comment must not name another
# linker.  The proof that LLD linked it is either the linker's own
# "Linker: LLD" line in the .comment, or the build's record: a record that
# covers this exact file (its sha256) and names a linker that is still there
# and still reports LLD.
#
# A file that cannot be read, or that is not an ELF module of the kind the
# architecture uses, is refused: an unreadable or truncated file is not a
# module.  Every refusal names the fix (lld_fix) and, when the comment names
# another linker, names that linker too: the message the user reads is an
# action, not a dead end.
lld_check() {
	_lck_f=$1
	_lck_a=${2:-$(hookarch)}
	if [ ! -f "$_lck_f" ] || [ ! -r "$_lck_f" ]; then
		die "$_lck_f cannot be read: a module that cannot be read is not a module. $(lld_fix)"
	fi
	_lck_k=$(lld_elf_kind "$_lck_a")
	if ! readelf -h "$_lck_f" 2>/dev/null | grep -q "$_lck_k"; then
		die "$_lck_f is not an ELF module: readelf does not read it as a $_lck_k, which is what a $_lck_a module is. $(lld_fix)"
	fi
	_lck_c=$(readelf -p .comment "$_lck_f" 2>/dev/null || true)
	# The comment names the linker that did it when it names one at all:
	# the refusal says which linker it was, not only that it was not LLD.
	_lck_other=$(printf '%s\n' "$_lck_c" | grep -i -m1 'GNU ld\|GNU gold\|gold\|mold\|ld\.bfd\|BFD' 2>/dev/null | sed 's/^[[:space:]]*//' || true)
	if [ -n "$_lck_other" ]; then
		die "$_lck_f was not linked by LLD: its comment names another linker ($_lck_other). $(lld_fix)"
	fi
	# LLD writes "Linker: LLD <version>" into the .comment of what it links
	# (Mark's call, #2375: the stock arm64 modules and gb10smmu.ko carry no
	# build record).  The check guards against an accidental GNU ld link,
	# not against a forged file: a comment that names another linker is
	# refused above.
	if printf '%s\n' "$_lck_c" | grep -q 'Linker: LLD'; then
		return 0
	fi
	# The comment does not name the linker, so the build's record is the
	# evidence, and it is tied to this exact file.
	if [ -z "${lld_provenance:-}" ] || [ ! -f "$lld_provenance" ]; then
		die "$_lck_f was not linked by LLD: the build recorded no linker for it. $(lld_fix)"
	fi
	_lck_h=$(sha256 -q "$_lck_f") || die "cannot read $_lck_f"
	_lck_l=$(awk -v h="$_lck_h" '$1 == h { print $2; exit }' "$lld_provenance" 2>/dev/null || true)
	if [ -z "$_lck_l" ]; then
		die "$_lck_f was not linked by LLD: the build recorded no linker for it. $(lld_fix)"
	fi
	if [ ! -x "$_lck_l" ]; then
		die "$_lck_f was not linked by LLD: the recorded linker $_lck_l is not there. $(lld_fix)"
	fi
	if ! "$_lck_l" --version 2>/dev/null | head -n 1 | grep -q LLD; then
		die "$_lck_f was not linked by LLD: the recorded linker $_lck_l does not report LLD. $(lld_fix)"
	fi
	return 0
}

do_build() {
	setup
	ensure_work
	LOGDIR=$WORK/logs/make-build
	rm -rf -- "$LOGDIR"
	mkdir -p -- "$LOGDIR"
	# The linker every module is linked with: resolved once, before
	# anything is linked, and passed to every link below (LD=).  The
	# record the build writes names this linker, so the check can say
	# which linker linked a file instead of reading the host's linker
	# after the fact.
	lld_linker_path=$(lld_linker) \
	    || die "the module link needs LLD: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again"
	export LD="$lld_linker_path"
	[ -f "$tarball" ] && [ -d "$ogkm_dir" ] || sh "$repo/scripts/fetch-sources.sh" "$WORK/sources"
	licence_current || die "the NVIDIA driver licence in $tarball has not been accepted: the licence now required is $(licence_identity "$(licence_text_hash || true)"): run make install-prereqs ACCEPT_NVIDIA_LICENSE=1 (or on a terminal)"
	tree_fits "$SYSDIR" || die "no kernel sources of the running kernel at $SYSDIR ($(os_version_of "$SYSDIR"), kernel $(running_osreldate)): run make install-prereqs"
	[ -d "$BSDSRCTOP/include" ] || die "no FreeBSD source top at $BSDSRCTOP: run make install-prereqs"
	[ -f "$DRMKMODDIR/linuxkpi_version.mk" ] || die "no drm-kmod sources at $DRMKMODDIR: run make install-prereqs"
	# Every build starts from an empty build directory: with an RM core
	# object left from an earlier build, shim pass 1 would link and the
	# exit-3 check below would mean nothing.
	rm -rf -- "$WORK/build"
	mkdir -p -- "$WORK/build"
	step prepare-tree sh "$repo/scripts/prepare-tree.sh"
	_mt=$(module_table)
	while IFS='|' read -r _label _ko; do
		case $_label in
		firmware)
			step firmware sh "$repo/scripts/build-firmware.sh"
			;;
		nvidia)
			step rmcore sh "$repo/scripts/build-rmcore.sh"
			# Pass 1 compiles the OS layer.  On aarch64 it must fail
			# at the link with exit 3 (no aarch64 RM core linked yet:
			# NVIDIA's prebuilt nv-kernel.o is an x86-64 object).  On
			# amd64 that prebuilt object is an amd64 object, so the
			# link may succeed (exit 0); that is only a compile check.
			# build-stubs.sh and the second shim pass below must run
			# either way, so the finished nvidia.ko is linked against
			# the open core (nv-kernel-gb10.o) and not left on the
			# prebuilt blob.
			_shim_arch=$(hookarch)
			if [ "$_shim_arch" = amd64 ]; then
				_shim_want='0 or 3'
			else
				_shim_want='3'
			fi
			note "build: shim pass 1 (expected exit $_shim_want)"
			_rc=0
			sh "$repo/scripts/build-shim.sh" > "$LOGDIR/shim-pass1.log" 2>&1 || _rc=$?
			# exit 3 is the aarch64 result and is allowed everywhere;
			# exit 0 is allowed on amd64 only.
			_shim_ok=0
			case $_shim_arch:$_rc in
			amd64:0 | *:3) _shim_ok=1 ;;
			esac
			[ "$_shim_ok" = 1 ] || { tail -n 20 "$LOGDIR/shim-pass1.log" >&2; die "shim pass 1 exited $_rc, not $_shim_want; log $LOGDIR/shim-pass1.log"; }
			step stubs sh "$repo/scripts/build-stubs.sh"
			step nvidia sh "$repo/scripts/build-shim.sh"
			;;
		nvidia-modeset)
			step rmcore-modeset sh "$repo/scripts/build-rmcore.sh" --core=nvidia-modeset
			step nvidia-modeset sh "$repo/scripts/build-shim.sh" --module=nvidia-modeset
			;;
		*)
			step "$_label" sh "$repo/scripts/build-shim.sh" --module="$_label"
			;;
		esac
	done <<EOF
$_mt
EOF
	build_drm
	build_libnvrm
	for _ko in $(module_list); do
		[ -f "$TREE/$_ko" ] || die "missing after the build: $TREE/$_ko"
		lld_record "$TREE/$_ko"
		lld_check "$TREE/$_ko"
	done
	# The modules of the platforms, next to the other ones.
	for _pl in $PLATFORMS; do ${_pl}_platform_build; done
	# The console modules: vt_share.ko and nvidia_console.ko.  Built and
	# checked here, never loaded and not installed: the console backend
	# is switched on by a test boot, not by make install.
	step console sh "$repo/scripts/build-console.sh"
	for _ko in vt_share nvidia_console; do
		[ -s "$WORK/build/$_ko.ko" ] || die "missing after the build: $WORK/build/$_ko.ko"
		lld_check "$WORK/build/$_ko.ko"
	done
	build_stamp > "$WORK/build/stamp"
	note "build: OK (logs in $LOGDIR)"
}

# drm.ko and dmabuf.ko from DRMKMODDIR (only those two of drm-kmod: the
# GPU drivers in it are not needed), objects under WORK.  They are built
# only where drm_buildable says so (the architecture, never the
# destination: install decides with drm_wanted); otherwise the DRM modules already
# installed are used (FreeBSD's drm-kmod packages on amd64, or a drm.ko
# installed by someone else), so nothing is built, checked or copied here.
build_drm() {
	if ! drm_buildable; then
		note "build: the packaged drm.ko is used; drm.ko and dmabuf.ko are not built here"
		return 0
	fi
	[ -n "${lld_linker_path:-}" ] || die "no pinned linker for drm.ko. Put /usr/bin ahead of /usr/local/bin in PATH so the base ld.lld is found, then run make build again."
	mkdir -p -- "$DRMOBJ"
	step drm-obj env MAKEOBJDIRPREFIX="$DRMOBJ" /usr/bin/make -C "$DRMKMODDIR" \
	    LD="$lld_linker_path" SYSDIR="$SYSDIR" KMODS="dmabuf drm" WITHOUT_CTF=yes DEBUG_FLAGS= obj
	step drm env MAKEOBJDIRPREFIX="$DRMOBJ" /usr/bin/make -C "$DRMKMODDIR" \
	    LD="$lld_linker_path" SYSDIR="$SYSDIR" KMODS="dmabuf drm" WITHOUT_CTF=yes DEBUG_FLAGS= -j "$(sysctl -n hw.ncpu)" all
	for _k in drm dmabuf; do
		_f=$(find "$DRMOBJ" -name "$_k.ko" -type f | sed -n 1p)
		[ -n "$_f" ] || die "build: $_k.ko not found under $DRMOBJ"
		lld_record "$_f"
		lld_check "$_f"
		cp -- "$_f" "$WORK/build/$_k.ko"
	done
}

# libnvrm, nvrm-info and gpu-smi build with their objects under WORK
# (MAKEOBJDIR), so the checkout stays clean.
build_libnvrm() {
	rm -rf -- "$LIBOBJ"
	mkdir -p -- "$LIBOBJ/lib" "$LIBOBJ/info" "$LIBOBJ/gpusmi"
	step libnvrm env MAKEOBJDIR="$LIBOBJ/lib" OGKM="$ogkm_dir" /usr/bin/make -C "$repo/lib/libnvrm"
	step nvrm-info env MAKEOBJDIR="$LIBOBJ/info" LIBNVRM_OBJ="$LIBOBJ/lib" /usr/bin/make -C "$repo/lib/libnvrm/nvrm-info"
	step gpu-smi env MAKEOBJDIR="$LIBOBJ/gpusmi" LIBNVRM_OBJ="$LIBOBJ/lib" /usr/bin/make -C "$repo/lib/libnvrm/gpu-smi"
}

# Build stamp: what the modules were built from.  install rebuilds when it
# differs: another kernel tree or source top, other drm-kmod sources, new
# patches or scripts.
build_stamp() {
	printf 'sysdir %s %s\n' "$SYSDIR" "$(os_version_of "$SYSDIR")"
	printf 'bsdsrctop %s\n' "$BSDSRCTOP"
	_drm=
	[ -f "$DRMKMODDIR/linuxkpi_version.mk" ] && _drm=$(sha256 -q "$DRMKMODDIR/linuxkpi_version.mk")
	[ -d "$DRMKMODDIR/.git" ] && _drm="$_drm $(git -C "$DRMKMODDIR" rev-parse HEAD 2>/dev/null || true)"
	printf 'drmkmoddir %s %s\n' "$DRMKMODDIR" "$_drm"
	printf 'tree %s\n' "$(cd "$repo" && find SOURCES patches scripts src driver lib rc.d man -type f | sort | xargs sha256 -q | sha256 -q)"
}
