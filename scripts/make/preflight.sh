#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# preflight.sh - the items of make preflight, the JSON contract and the text and JSON documents it prints.

# --- preflight ------------------------------------------------------------

# Items are kept as lines "name|state|reason|fix" in $items.
items=
add_item() {
	items="$items$1|$2|$3|$4
"
}

# esc_bytes MODE: stdin in, stdout out, one byte at a time (od(1) hands awk(1)
# every byte as hex, so no byte value is special and no placeholder byte
# exists).  This is the only byte decoder and the only escape table.  A byte
# of 0x80 or more is never touched: valid UTF-8 stays as it is.
#   MODE json  backslash, quote, and every control character 0x00-0x1f and
#              0x7f as a JSON escape (\n \r \t \b \f, or \u00XX).
#   MODE blk   backslash as \\, "|" as \p, newline as \n, carriage return as
#              \r, "$" as \$, "`" as \`, every other control character
#              0x00-0x1f and 0x7f as \xHH.  A dollar sign and a backtick
#              are escaped as well: a record holds data the user typed (a
#              PREFIX), and no shell that reads a record may expand it.
#   MODE unblk the inverse of blk: any byte round-trips.
# The escapes the two encodings share (92 10 13) are written once, below.
esc_bytes() {
	LC_ALL=C od -An -v -tx1 | LC_ALL=C awk -v mode="$1" '
	function hv(c) { return index("0123456789abcdef", tolower(c)) - 1 }
	BEGIN {
		# the table: byte code and the letter after the backslash; the
		# first three are shared by json and blk
		ncode = split("92 10 13", code, " "); split("\\ n r", letter, " ")
		if (mode == "json") {
			split("34 9 8 12", xcode, " "); split("\" t b f", xletter, " ")
		} else {
			# the pipe, the dollar sign and the backtick: a record
			# that carries one of them raw would be split by the
			# reader, or expanded by any shell that reads it
			split("124 36 96", xcode, " ")
			split("p", xletter, " ")
			xletter[2] = "$"
			xletter[3] = "`"
		}
		for (k = 1; k in xcode; k++) { ncode++; code[ncode] = xcode[k]; letter[ncode] = xletter[k] }
		for (k = 1; k <= ncode; k++) { enc[code[k]] = letter[k]; dec[letter[k]] = code[k] }
		st = 0
	}
	{
		for (i = 1; i <= NF; i++) {
			h = $i
			n = hv(substr(h, 1, 1)) * 16 + hv(substr(h, 2, 1))
			if (mode == "unblk") {
				if (st == 0) {
					if (n == 92) st = 1
					else printf "%c", n
				} else if (st == 1) {
					st = 0
					c = sprintf("%c", n)
					if (c == "x") st = 2
					else if (c in dec) printf "%c", dec[c]
					else printf "%c", n
				} else if (st == 2) {
					hi = hv(sprintf("%c", n)); st = 3
				} else {
					printf "%c", hi * 16 + hv(sprintf("%c", n))
					st = 0
				}
			} else if (n in enc) printf "\\%s", enc[n]
			else if (n < 32 || n == 127) {
				if (mode == "json") printf "\\u00%s", h
				else printf "\\x%s", h
			} else printf "%c", n
		}
	}'
}

json_str() {
	printf '%s' "$1" | esc_bytes json
}

# nvidia_devices: one line "selector vendor device class" per NVIDIA display
# device pciconf(8) reports (vendor 0x10de, class 0x03); never a guessed
# device node.  Fails when pciconf itself fails.
nvidia_devices() {
	_pci=$("$_pciconf" -l 2>/dev/null) || return 1
	printf '%s\n' "$_pci" | awk '
		{
			sel = $1; sub(/:$/, "", sel); v = ""; d = ""; c = ""
			for (i = 2; i <= NF; i++) {
				if ($i ~ /^vendor=/) v = substr($i, 8)
				else if ($i ~ /^device=/) d = substr($i, 8)
				else if ($i ~ /^class=/) c = substr($i, 7)
			}
			if (v == "0x10de" && c ~ /^0x03/) print sel, v, d, c
		}'
}

collect_preflight() {
	setup
	items=
	_pciconf=$(mk_hook GB10_TEST_PCICONF pciconf) || _pciconf=pciconf
	_sysctl=$(mk_hook GB10_TEST_SYSCTL sysctl) || _sysctl=sysctl
	_os=$(HookOS)
	_arch=$(hookarch)
	_machine=$(mk_hook GB10_TEST_MACHINE_ARCH "$_arch") || _machine=$_arch
	_run=$(running_osreldate)
	if [ "$_os" = FreeBSD ] && { [ "$_arch" = aarch64 ] || [ "$_arch" = amd64 ]; }; then
		add_item platform ok "FreeBSD $(uname -r) $_arch" ""
	else
		add_item platform missing "$_os $_arch: this repository builds the FreeBSD driver for aarch64 and amd64" "run this on FreeBSD aarch64 or amd64"
	fi
	if ! _tt=$(tool_table) || [ -z "$_tt" ]; then
		add_item tools missing "the tool table could not be read" "fix scripts/make/common.sh: tool_table must name the tools this install needs"
		_tt=
	fi
	while read -r _t _src; do
		[ -n "$_t" ] || continue
		if command -v "$_t" >/dev/null 2>&1; then
			add_item "tool:$_t" ok "$(command -v "$_t")" ""
		elif [ "$_src" = base ]; then
			add_item "tool:$_t" missing "not on PATH: part of the FreeBSD base system" "reinstall the base system component that holds $_t"
		else
			add_item "tool:$_t" missing "not on PATH" "make install-prereqs (pkg $_src)"
		fi
	done <<EOF
$_tt
EOF
	if /usr/bin/ld --version 2>/dev/null | grep -q LLD; then
		add_item "tool:ld" ok "/usr/bin/ld is LLD" ""
	else
		add_item "tool:ld" missing "/usr/bin/ld is not LLD: a module linked by GNU ld does not load" "restore the base system linker (/usr/bin/ld from the base toolchain)"
	fi
	if [ -f "$tarball" ] && [ -d "$ogkm_dir" ]; then
		add_item sources ok "$WORK/sources" ""
	else
		add_item sources missing "NVIDIA sources not fetched into $WORK/sources" "make install-prereqs"
	fi
	if licence_current; then
		add_item licence ok "NVIDIA driver licence $(sed -n 2p "$licence_ok")" ""
	elif [ -f "$licence_ok" ] && [ -f "$tarball" ]; then
		# The acceptance on record is for another licence text: it is not
		# an acceptance of the licence now required, so the install stays
		# blocked.  The reason names both: the licence now required and
		# the one the record names.
		_lnow=$(licence_text_hash) || _lnow=
		_lold=$(sed -n 1p "$licence_ok" 2>/dev/null || true)
		add_item licence missing "the NVIDIA driver licence in the tarball changed since it was accepted; the licence now required is $(licence_identity "$_lnow"); the acceptance on record is for sha256:$_lold$(licence_alternatives)" "$(licence_fix)"
	elif [ -n "$(licence_setting)" ]; then
		add_item licence warn "NVIDIA driver licence: $(licence_setting) is set; $licence_run records the acceptance" "$licence_run$licence_settings $(licence_setting)"
	else
		add_item licence missing "NVIDIA's terms ask you to read and accept the driver licence before install; YES=1 alone does not accept it$(licence_alternatives)" "$(licence_fix)"
	fi
	_have=$(os_version_of "$SYSDIR")
	if tree_fits "$SYSDIR"; then
		add_item sysdir ok "$SYSDIR (__FreeBSD_version $_have, kernel $_run)" ""
	elif [ -n "$_have" ]; then
		add_item sysdir missing "$SYSDIR is __FreeBSD_version $_have, the running kernel is $_run" "make install-prereqs, or SYSDIR= a tree of the running kernel"
	else
		add_item sysdir missing "no kernel sources at $SYSDIR" "make install-prereqs"
	fi
	if [ -d "$BSDSRCTOP/include" ] && [ -d "$BSDSRCTOP/sys" ]; then
		add_item bsdsrctop ok "$BSDSRCTOP" ""
	else
		add_item bsdsrctop missing "no FreeBSD source top (include/ and sys/) at $BSDSRCTOP" "make install-prereqs, or BSDSRCTOP="
	fi
	if [ -f "$DRMKMODDIR/linuxkpi_version.mk" ]; then
		add_item drmkmoddir ok "$DRMKMODDIR" ""
	else
		add_item drmkmoddir missing "no drm-kmod sources at $DRMKMODDIR" "make install-prereqs, or DRMKMODDIR= the tree of the installed drm.ko"
	fi
	if foreign_drm "$DESTDIR"; then
		add_item drm.ko ok "$DESTDIR/boot/modules/drm.ko is installed by someone else: nvidia-drm builds against DRMKMODDIR, which must be its source" ""
	elif [ "$_arch" = amd64 ]; then
		add_item drm.ko missing "no drm.ko in $DESTDIR/boot/modules: on amd64 the DRM module comes from FreeBSD's drm-kmod packages, not from this repository" "pkg install drm-kmod (FreeBSD's drm-kmod packages provide drm.ko and dmabuf.ko)"
	else
		add_item drm.ko ok "make install installs drm.ko and dmabuf.ko built from $DRMKMODDIR (FreeBSD's drm-kmod packages are amd64-only)" ""
	fi
	kernel_patch_items
	# A failed package query is a missing item whatever the root method.
	_pkq_failed=0
	if ! _rootpk=$(pkgs_needed_list); then
		add_item "$pkg_blocker_name" missing "$(pkg_blocker_reason "$_rootpk")" "$pkg_blocker_fix"
		_pkq_failed=1
		_rootpk=
	fi
	_rm=$(root_method)
	case $_rm in
	none)
		# Packages (and the pkg bootstrap) always install as root, whoever
		# owns DESTDIR: a missing root method is then a blocker up front.
		_root_fix="pkg install doas, then a permit line for $(id -un) in /usr/local/etc/doas.conf"
		if [ "$_pkq_failed" = 1 ]; then
			: # the packages item above already says why
		elif [ -n "$_rootpk" ] && [ "$(id -u)" != 0 ]; then
			add_item root missing "packages must be installed as root ($_rootpk), and there is no doas rule or sudo for $(id -un)" "$_root_fix"
		elif destdir_user_owned; then
			add_item root ok "no root helper needed for a user-owned DESTDIR install" ""
		elif [ -n "$DESTDIR" ]; then
			add_item root missing "DESTDIR $DESTDIR is not owned by $(id -un): installing there needs root, and there is no doas rule or sudo for $(id -un)" "$_root_fix, or use a DESTDIR you own"
		else
			add_item root missing "no doas rule or sudo for $(id -un), and su needs a terminal and membership of wheel" "$_root_fix"
		fi
		;;
	su) add_item root ok "su (asks for the root password)" "" ;;
	*) add_item root ok "$_rm" "" ;;
	esac
	# pciconf failing is "could not look", never "no device"; it is
	# reported, and it does not fail preflight (the build needs no GPU)
	_pcierr=0
	_devs=$(nvidia_devices) || _pcierr=1
	gpu_support_rows
	if [ "$_pcierr" = 1 ]; then
		_device="device check unavailable"
	elif [ -n "$_devs" ]; then
		_device="NVIDIA device present"
	else
		_device="no NVIDIA device"
	fi
	_missing=$(printf '%s' "$items" | awk -F'|' '$2 == "missing"' | wc -l | tr -d ' ')
}

# render_preflight renders only what collect_preflight found.  Keeping collection
# separate lets make install inspect the same items without printing a second,
# incompatible report in its JSON and JSONL modes.
render_preflight() {
	if [ "${MK_JSON:-0}" = 1 ]; then
		printf '{\n  "schema_version": "%s", "schema_major": %s, "schema_minor": %s,\n  "tool": "preflight",\n' \
		    "$PREFLIGHT_SCHEMA_VERSION" "$PREFLIGHT_SCHEMA_MAJOR" "$PREFLIGHT_SCHEMA_MINOR"
		printf '  "purpose": "%s",\n' "$(json_str "${MK_PURPOSE:-application}")"
		printf '  "metadata": {"os": "%s", "arch": "%s", "release": "%s", "osreldate": "%s", "work": "%s"},\n' \
		    "$(json_str "$_os")" "$(json_str "$_arch")" "$(json_str "$(uname -r)")" "$(json_str "$_run")" "$(json_str "$WORK")"
		printf '  "status": ['
		_i=0
		printf '%s' "$items" | while IFS='|' read -r _n _s _r _f; do
			[ "$_i" = 0 ] || printf ','
			printf '\n    {"index": %s, "name": "%s", "state": "%s", "available": %s, "reason": "%s", "fix": "%s"}' \
			    "$_i" "$(json_str "$_n")" "$_s" "$([ "$_s" = ok ] && echo true || echo false)" \
			    "$(json_str "$_r")" "$(json_str "$_f")"
			_i=$((_i + 1))
		done
		printf '\n  ],\n  "items": ['
		_i=0
		printf '%s' "$_devrows" | while IFS='|' read -r _sel _v _d _c _st _ar _src _rs; do
			[ -n "$_sel" ] || continue
			[ "$_i" = 0 ] || printf ','
			if [ -n "$_ar" ]; then _arj="\"$(json_str "$_ar")\""; else _arj=null; fi
			printf '\n    {"index": %s, "selector": "%s", "vendor": "%s", "device": "%s", "class": "%s", "support": {"state": "%s", "architecture": %s, "source": "%s", "reason": "%s"}}' \
			    "$_i" "$(json_str "$_sel")" "$_v" "$_d" "$_c" "$_st" "$_arj" "$_src" \
			    "$(json_str "$(blk_unesc "$_rs")")"
			_i=$((_i + 1))
		done
		printf '\n  ],\n'
		if [ -n "$_minarch" ]; then
			IFS='|' read -r _mv _mn _ms <<EOF
$_minarch
EOF
			if [ -n "$_mn" ]; then
				_mnj="\"$(json_str "$_mn")\""
			else
				_mnj=null
			fi
			printf '  "min_architecture": {"value": %s, "name": %s, "source": "%s"},\n' \
			    "$_mv" "$_mnj" "$_ms"
		else
			printf '  "min_architecture": {"value": null, "name": null, "source": "unavailable"},\n'
		fi
		printf '  "device": "%s",\n  "missing": %s\n}\n' "$_device" "$_missing"
	else
		printf 'preflight: purpose=%s os=%s arch=%s work=%s\n' "${MK_PURPOSE:-application}" "$_os" "$_arch" "$WORK"
		printf '%s' "$items" | while IFS='|' read -r _n _s _r _f; do
			if [ "$_s" = ok ]; then
				printf 'ok    %s: %s\n' "$_n" "$_r"
			elif [ "$_s" = warn ]; then
				printf 'warn  %s: %s%s\n' "$_n" "$_r" "${_f:+ ($_f)}"
			else
				printf 'miss  %s: %s%s\n' "$_n" "$_r" "${_f:+ (fix: $_f)}"
			fi
		done
		if [ -n "$_devrows" ]; then
			printf '%s' "$_devrows" | while IFS='|' read -r _sel _v _d _c _st _ar _src _rs; do
				[ -n "$_sel" ] || continue
				printf 'gpu   %s %s %s %s: %s\n' "$_sel" "$_v" "$_d" "$_c" \
				    "$(gpu_support_text "$_st")"
				printf '      %s\n' "$(blk_unesc "$_rs")"
			done
		fi
		if [ "$_pcierr" = 1 ]; then
			printf 'gpu   %s: pciconf -l failed (the build and install need no GPU)\n' "$_device"
		else
			printf 'gpu   %s (the build and install need no GPU)\n' "$_device"
		fi
		printf 'preflight: %s missing\n' "$_missing"
	fi
	[ "$_missing" = 0 ]
}

do_preflight() {
	# The licence fix of this view names install-prereqs, but it keeps the
	# settings that change where the install goes, like every other fix.
	licence_settings=$(install_settings)
	collect_preflight
	render_preflight
}
