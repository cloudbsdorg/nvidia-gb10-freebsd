#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# archfloor.sh - the GPU support verdicts: the architecture table of the driver
# header, read as the one table of record, and the platform-wide checks that
# go with it (a foreign drm.ko, the Altra machine, the kernel patch items and
# the support rows).

# --- GPU support verdicts (Track #2457) ----------------------------------
#
# nvidia.ko attaches to GA10x (RTX 30) and later only.  preflight
# says, for each NVIDIA display device, whether the driver will take it.
# When nvidia.ko is loaded the kernel decides (what it attached, what it
# refused: hw.nvidia.flagged); otherwise the chip name pciconf -lv gives is
# looked up in the table of driver/core/archfloor/nv_arch_floor.h, which this
# reads with awk: the values live in that one file and nowhere else.  Missing
# the GPU is never a missing item: the build needs none.

arch_floor_header() {
	printf '%s\n' "$repo/driver/core/archfloor/nv_arch_floor.h"
}

# arch_floor_table CHIP MACHINE: with no chip, the architecture table of the
# header, one record per line:
#   floor <value> <name> <label>
#   arch  <value> <name> <chip key>
#   fw    <architecture> <implementation> <chip> <image> <machines>
# and with a chip the verdict for it: "state|architecture|reason".
# This is the one program that reads the header: a value is 0x and one or two
# hexadecimal digits, the numbers are compared as numbers, and anything
# malformed prints nothing and fails.  Every caller then fails closed: no
# verdict at all, and no floor.
arch_floor_table() {
	[ -r "$(arch_floor_header)" ] || return 1
	awk -v chip="${1:-}" -v machine="${2:-}" '
	function hexnum(s,   i, c, v, d) {
		if (s !~ /^0x[0-9a-fA-F]{1,2}$/) return -1
		d = 0
		for (i = 3; i <= length(s); i++) {
			c = tolower(substr(s, i, 1))
			# the value of the digit: a number, not a difference of
			# two strings (awk reads a non-numeric string as 0, so
			# "b" - "a" is 0 and every digit from b to f would be
			# read as ten)
			v = index("0123456789abcdef", c) - 1
			if (v < 0) return -1
			d = d * 16 + v
		}
		return d
	}
	function quoted(s) {
		if (match(s, /"[^"]*"/) == 0) return ""
		return substr(s, RSTART + 1, RLENGTH - 2)
	}
	function unquoted(s) {
		if (s !~ /^"[^"]*"$/) return ""
		return substr(s, 2, length(s) - 2)
	}
	function bad(what) {
		printf "the architecture table is malformed: %s\n", what > "/dev/stderr"
		malformed = 1
	}
	function machine_in(list, m,   n, f, i) {
		n = split(list, f, "[ \t]+")
		for (i = 1; i <= n; i++)
			if (f[i] == m) return 1
		return 0
	}
	function chip_matches(c, row,   rest) {
		if (substr(c, 1, length(row)) != row) return 0
		rest = substr(c, length(row) + 1, 1)
		return (rest !~ /^[0-9]$/)
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE" {
		fv = hexnum($3)
		if (fv < 0) {
			bad("the floor value")
		} else {
			floor = fv
		}
		havefloor = 1
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE_NAME" {
		fname = quoted($0)
		if (fname == "") bad("the floor name")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE_LABEL" {
		flabel = quoted($0)
		if (flabel == "") bad("the floor label")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_ARCH_COUNT" {
		acount = $3 + 0
		if (acount < 1) bad("the number of architecture rows")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_FIRMWARE_COUNT" {
		fwcount = $3 + 0
		if (fwcount < 0) bad("the number of firmware rows")
	}
	# A comment says what a row is; it is not a row.
	/^[ \t]*\*/ { next }
	# A macro definition names the row macro; it is not a row either.
	/^#define/ { next }
	# A line that starts with the row macro is a row, indented or not: a
	# row that is not indented, one with a space after the macro name and
	# one whose fields are wrong are all rows the reader did not
	# understand, and the reader says so instead of dropping the row and
	# answering about a table it did not read.  A line that only has the
	# letters ROW inside (a word, a name, a comment) is not a row; a row
	# whose macro name is misspelt is not seen here and is caught by the
	# count of rows the header declares.
	/^[ \t]*ROW[ \t]*\(/ {
		line = $0
		if (line !~ /^[ \t]+ROW\(/) {
			bad("a row that is not an indented row")
			next
		}
		sub(/^[ \t]+ROW\(/, "", line)
		if (match(line, /\)/) == 0) {
			bad("a row without a closing parenthesis")
			next
		}
		line = substr(line, 1, RSTART - 1)
		n = split(line, a, ",[ \t]*")
		if (n == 3) {
			v = hexnum(a[1]); nm = unquoted(a[2]); pre = unquoted(a[3])
			if (v < 0 || nm == "" || pre == "") {
				bad("an architecture row")
				next
			}
			narch++
			archval[narch] = v; archname[narch] = nm; archpre[narch] = pre
			for (j = 1; j < narch; j++)
				if (archpre[j] == pre) {
					bad("two architecture rows with the chip key " pre)
					next
				}
		} else if (n == 5) {
			av = hexnum(a[1]); iv = hexnum(a[2])
			ch = unquoted(a[3]); im = unquoted(a[4]); mac = unquoted(a[5])
			if (av < 0 || iv < 0 || ch == "" || im == "" || mac == "") {
				bad("a firmware row")
				next
			}
			nfw++
			fwarch[nfw] = av; fwimpl[nfw] = iv; fwchip[nfw] = ch
			fwimage[nfw] = im; fwmach[nfw] = mac
		} else {
			bad("a row with the wrong number of fields")
		}
	}
	END {
		if (malformed) exit 1
		if (!havefloor || floor < 0 || fname == "" || flabel == "") {
			bad("the floor, its name or its label")
			exit 1
		}
		if (narch == 0) {
			bad("no architecture row")
			exit 1
		}
		# The number of rows has to be the number the header declares: a
		# row the reader did not understand fails the read instead of
		# making the table shorter.
		if (narch != acount) {
			bad("the number of architecture rows is " narch ", the header declares " acount)
			exit 1
		}
		if (nfw != fwcount) {
			bad("the number of firmware rows is " nfw ", the header declares " fwcount)
			exit 1
		}
		if (chip == "") {
			printf "floor %d %s %s\n", floor, fname, flabel
			for (i = 1; i <= narch; i++)
				printf "arch %d %s %s\n", archval[i], archname[i], archpre[i]
			for (i = 1; i <= nfw; i++)
				printf "fw %d %d %s %s %s\n", fwarch[i], fwimpl[i], fwchip[i], \
			    fwimage[i], fwmach[i]
			exit 0
		}
		if (chip !~ /^[A-Z][A-Z][0-9][0-9]/) {
			print "unknown||no chip name in the PCI device name; nvidia.ko decides when it probes"
			exit 0
		}
		# The chip key is the first four characters of the chip name
		# (GM10, GM20, GV11, ...): the key tells the families apart,
		# which the two-letter prefix cannot.
		p = substr(chip, 1, 4); best = -1; an = ""
		for (i = 1; i <= narch; i++)
			if (archpre[i] == p && archval[i] > best) {
				best = archval[i]; an = archname[i]
			}
		if (best < 0) {
			print "unknown||unknown chip " chip "; nvidia.ko decides when it probes"
			exit 0
		}
		# Every name in the table is a chip family; the value column
		# carries the name of the row the chip belongs to.
		if (best < floor) {
			print "below-floor|" an "|" chip " belongs to the " an \
			    " chip family; this driver supports " flabel " and later"
			exit 0
		}
		for (j = 1; j <= nfw; j++)
			if (chip_matches(chip, fwchip[j]) && !machine_in(fwmach[j], machine)) {
				print "no-firmware|" an "|" chip " belongs to the " \
				    an " chip family and needs the " fwimage[j] \
				    " firmware; only the " fwmach[j] " build carries it"
				exit 0
			}
		print "supported|" an "|" chip " belongs to the " an " chip family"
		exit 0
	}
	' "$(arch_floor_header)"
}

# floor_from_header: "value|name" of the floor the header declares; fails when
# the header cannot be read or does not declare one.
floor_from_header() {
	_t=$(arch_floor_table) || return 1
	_f=$(printf '%s\n' "$_t" | awk '$1 == "floor" { print $2 "|" $3; exit }')
	[ -n "$_f" ] || return 1
	printf '%s\n' "$_f"
}

# arch_floor_families: the chip family names the header's table has, one per
# line.  The header is the one source of the names.
arch_floor_families() {
	_t=$(arch_floor_table) || return 1
	printf '%s\n' "$_t" | awk '$1 == "arch" { print $3 }'
}

# chip_family_name NAME: NAME as a chip family of the header's table.  Prints
# nothing when NAME is not one of them.
#
# A nvidia.ko older than this build answers hw.nvidia.min_architecture_name
# with the marketing name of the generation ("Ampere").  The names this build
# publishes are chip families, so a document that carried the old name would
# be a document its own schema rejects.  The old names that name exactly one
# chip family are translated here; the ones that name two ("Volta" was GV10x
# or GV11x, "Maxwell" GM10x or GM20x, "Blackwell" GB10x or GB20x) are
# refused: the name is left out rather than guessed.
chip_family_name() {
	_n=$1
	[ -n "$_n" ] || return 0
	for _f in $(arch_floor_families); do
		if [ "$_f" = "$_n" ]; then
			printf '%s\n' "$_n"
			return 0
		fi
	done
	case $_n in
	Ampere) printf 'GA10x\n' ;;
	Turing) printf 'TU10x\n' ;;
	Pascal) printf 'GP10x\n' ;;
	Ada) printf 'AD10x\n' ;;
	Hopper) printf 'GH100\n' ;;
	*) return 0 ;;
	esac
}

# pci_vendors_support CHIP MACHINE: "state|architecture|reason" from the chip
# name (first word of the pciconf device name, for example TU104) and the
# header's tables.  A GSP image this build lacks is no-firmware.
pci_vendors_support() {
	if ! _t=$(arch_floor_table "$1" "$2"); then
		printf 'unknown||the architecture table is unreadable; nvidia.ko decides when it probes\n'
		return 0
	fi
	printf '%s\n' "$_t"
}

# sel_location SELECTOR: the PCI location of a pciconf selector such as
# vgapci1@pci0:13:0:0: the part after the @, in the decimal form pciconf
# prints.  Prints nothing for any other shape.
sel_location() {
	printf '%s\n' "$1" | awk '
	{
		s = $0; if (!sub(/^[^@]*@/, "", s)) exit
		if (s !~ /^pci[0-9]+:[0-9]+:[0-9]+:[0-9]+$/) exit
		print s
	}'
}

# sel_chip SELECTOR PCICONF-LV-OUTPUT: the first word of the device name pciconf
# -lv gives that selector (GB206 for 'GB206 [GeForce RTX 5060 Ti]'); nothing
# when there is none.
sel_chip() {
	printf '%s\n' "$2" | awk -v sel="$1:" -v q="'" '
	/^[^ \t]/ { inblk = ($1 == sel); next }
	inblk && /^[ \t]+device[ \t]*=/ {
		s = substr($0, index($0, q) + 1); s = substr(s, 1, index(s, q) - 1)
		split(s, w, " "); print w[1]; exit
	}'
}

# kernel_support VGAPCI LOCATION KERNEL-DEV KERNEL-REFUSED KERNEL-REFUSED-COUNT:
# "state|reason" from what nvidia.ko says about this device, which it decides
# itself.  KERNEL-DEV is "sysctl dev.nvidia" output (the attached nvidia
# children), KERNEL-REFUSED the text of hw.nvidia.flagged, and
# KERNEL-REFUSED-COUNT the value of hw.nvidia.flagged_count.
# The line of hw.nvidia.flagged is "<pciconf selector> <parent name>
# <device id> <keyword> <message>": the keyword is the fourth field, and it
# is the only thing this build accepts; anything else is "unknown" with the
# kernel's own message as the reason.
kernel_support() {
	# The verdict of the floor comes first: a GPU the floor refuses is in
	# hw.nvidia.flagged whether or not the refusal was enforced (while
	# hw.nvidia.enforce_floor is 0 the driver reports it and lets the
	# device attach), and a GPU the floor refuses is not a supported GPU
	# even when it attached.
	if [ -n "$2" ]; then
		_ks_ref=$(printf '%s\n' "$4" | awk -v loc="$2" '
		$1 == loc && NF >= 5 {
			m = $0; sub(/^[^ ]+ [^ ]+ [^ ]+ [^ ]+ /, "", m)
			print $4 "|" m; exit
		}')
		if [ -n "$_ks_ref" ]; then
			case ${_ks_ref%%|*} in
			below-floor|no-firmware|unknown|not-responding|unreadable)
				printf '%s\n' "$_ks_ref"
				;;
			*)
				printf 'unknown|%s\n' "${_ks_ref#*|}"
				;;
			esac
			return 0
		fi
	fi
	_ks_att=$(printf '%s\n' "$3" | awk -v v="$1" '
	$1 ~ /^dev\.nvidia\.[0-9]+\.%parent:$/ && $2 == v { print "yes"; exit }')
	if [ "$_ks_att" = yes ]; then
		printf 'supported|nvidia.ko attached to it\n'
		return 0
	fi
	# The kernel refused more GPUs than it lists: it says so, and the
	# number is the size of the list (NV_ARCH_FLOOR_MAX_REFUSED).
	_ks_lines=$(printf '%s\n' "$4" | grep -c . || true)
	case $5 in
	''|*[!0-9]*) ;;
	*)
		if [ "$5" -gt "$_ks_lines" ]; then
			printf 'unknown|nvidia.ko refused more GPUs than hw.nvidia.flagged lists (16); see dmesg for %s: nvidia:\n' "$1"
			return 0
		fi
		;;
	esac
	printf 'unknown|nvidia.ko has neither attached nor refused it; see dmesg | grep %s\n' "$1"
}

# gpu_support_text STATE: the verdict of a device, without the reason: the
# reason goes on the line under it.
gpu_support_text() {
	case $1 in
	supported) printf 'present, supported' ;;
	below-floor) printf 'present, below the supported floor' ;;
	no-firmware) printf 'present, cannot attach' ;;
	not-responding|unreadable) printf 'present, not attaching' ;;
	*) printf 'present, support unknown' ;;
	esac
}

# foreign_drm DESTDIR: 0 when DESTDIR/boot/modules/drm.ko exists and our
# manifest does not list it (someone else's drm-kmod is installed).
foreign_drm() {
	[ -f "$1/boot/modules/drm.ko" ] || return 1
	[ -f "$1$STATEDIR/installed.manifest" ] && awk '$1 == "/boot/modules/drm.ko"' "$1$STATEDIR/installed.manifest" | grep -q . && return 1
	return 0
}

# mcfg_is_altra: yes, no or unknown.  The ACPI MCFG table names an Ampere
# Altra (OEM ID Ampere, OEM table ID starting with Altra: the rule the
# driver and the kernel patches use).  Reading it needs /dev/mem, so a
# normal user gets unknown.
mcfg_is_altra() {
	_t=$(acpidump -t 2>/dev/null) || { echo unknown; return 0; }
	printf '%s\n' "$_t" | awk '
		/MCFG: Length/ { m = 1; next }
		m && /OEM ID=/ { id = $0; sub(/.*OEM ID=/, "", id) }
		m && /OEM Table ID=/ { t = $0; sub(/.*OEM Table ID=/, "", t); m = 0 }
		END { if (id ~ /^Ampere/ && t ~ /^Altra/) print "yes"; else print "no" }'
}

# kernel_patch_items: the kernel changes in kernel-patches/ (users apply
# them; make install never patches or rebuilds a kernel).  They are
# reported as warn: the build and install work without them.
#   hw.platform.quirks           the platform quirk registry (the first patch)
#   machdep.align_fixup          the arm64 kernel alignment fixup (Altra)
#   the Altra PCIe ECAM quirk    Altra only
kernel_patch_items() {
	_kp="see kernel-patches/README.md"
	[ "$(uname -p 2>/dev/null)" = aarch64 ] || return 0
	_altra=$(mcfg_is_altra)
	if sysctl -n hw.platform.quirks >/dev/null 2>&1; then
		add_item "kernel:platform-quirks" ok "hw.platform.quirks present" ""
	elif [ "$_altra" = no ]; then
		add_item "kernel:platform-quirks" ok "not needed: the ACPI MCFG table names no Ampere Altra" ""
	else
		add_item "kernel:platform-quirks" warn "no hw.platform.quirks; the platform quirk registry is needed on an Ampere Altra (MCFG says altra=$_altra)" "$_kp"
	fi
	if sysctl -n machdep.align_fixup >/dev/null 2>&1; then
		add_item "kernel:align-fixup" ok "machdep.align_fixup present" ""
	elif [ "$_altra" = no ]; then
		add_item "kernel:align-fixup" ok "not needed: the ACPI MCFG table names no Ampere Altra" ""
	else
		add_item "kernel:align-fixup" warn "no machdep.align_fixup; needed on an Ampere Altra (MCFG says altra=$_altra)" "$_kp"
	fi
	case $_altra in
	yes) add_item "kernel:altra" warn "an Ampere Altra (ACPI MCFG): it needs the platform quirk kernel patches (PCIe ECAM reads, forced device mappings, alignment fixup)" "$_kp" ;;
	no) add_item "kernel:altra" ok "not an Ampere Altra (ACPI MCFG)" "" ;;
	*) add_item "kernel:altra" warn "cannot read the ACPI MCFG table as $(id -un), so it is not known whether this is an Ampere Altra; an Altra needs the platform quirk patches" "$_kp; check with: doas acpidump -t | grep -A 8 MCFG" ;;
	esac
}

# gpu_support_rows: fill $_devrows, one line per NVIDIA display device,
# "selector|vendor|device|class|state|architecture|source|reason" (the reason
# escaped as blk_esc does), and $_minarch ("value|name|source").  Nothing here
# can fail preflight: a device nobody can classify is "unknown".
gpu_support_rows() {
	_devrows=
	_minarch=
	_k_on=0
	_nvmin=$("$_sysctl" -n hw.nvidia.min_architecture 2>/dev/null) || _nvmin=
	case $_nvmin in
	''|*[!0-9]*) ;;
	*) _k_on=1 ;;
	esac
	if [ "$_k_on" = 1 ]; then
		_nvname=$("$_sysctl" -n hw.nvidia.min_architecture_name 2>/dev/null) || _nvname=
		# a kernel older than this build answers with the marketing
		# name of the generation: the document must carry a chip
		# family, so the name is translated (chip_family_name) and
		# an ambiguous one is left out.
		_nvfamily=$(chip_family_name "$_nvname")
		_minarch="$_nvmin|$_nvfamily|kernel"
		_k_dev=$("$_sysctl" dev.nvidia 2>/dev/null) || _k_dev=
		# hw.nvidia.flagged; a kernel older than this build calls it refused
		_k_ref=$("$_sysctl" -n hw.nvidia.flagged 2>/dev/null) ||
		    _k_ref=$("$_sysctl" -n hw.nvidia.refused 2>/dev/null) || _k_ref=
		_k_count=$("$_sysctl" -n hw.nvidia.flagged_count 2>/dev/null) ||
		    _k_count=$("$_sysctl" -n hw.nvidia.refused_count 2>/dev/null) || _k_count=
	elif _fl=$(floor_from_header); then
		_minarch="$_fl|header"
	fi
	[ -n "$_devs" ] || return 0
	_pcv=$("$_pciconf" -lv 2>/dev/null) || _pcv=
	while read -r _sel _v _d _c; do
		[ -n "$_sel" ] || continue
		_loc=$(sel_location "$_sel")
		_chip=$(sel_chip "$_sel" "$_pcv")
		_ps=$(pci_vendors_support "$_chip" "$_machine") || _ps='unknown||no verdict'
		_parch=${_ps#*|}
		_parch=${_parch%%|*}
		if [ "$_k_on" = 1 ]; then
			_ksp=$(kernel_support "${_sel%%@*}" "$_loc" "$_k_dev" "$_k_ref" "$_k_count")
			_st=${_ksp%%|*}
			_rs=${_ksp#*|}
			_src=kernel
		else
			_st=${_ps%%|*}
			_rs=${_ps#*|*|}
			_src=pci_vendors
		fi
		_devrows="$_devrows$_sel|$_v|$_d|$_c|$_st|$_parch|$_src|$(blk_esc "$_rs")
"
	done <<EOF
$_devs
EOF
}
