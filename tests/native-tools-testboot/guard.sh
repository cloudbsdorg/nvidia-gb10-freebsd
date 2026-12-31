# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# guard.sh - the no-Linux guard of the native-tools test boot, sourced by the rc one-shot
# nvidia_native_tools_testboot and by tests/native_tools_kit_test.sh.  It only reads: kldstat output, a sysctl
# answer, ELF headers and ktrace dumps.  Each function prints one line "<status> <detail>" on standard output, with
# status pass, fail or error, and returns 0 for pass, 1 for fail, 2 for error.  error means the guard could not look:
# it is never read as "found nothing".
#
# The rc.conf and rc.d helpers (guard_rcconf_values, guard_rcconf_value, guard_rcconf_isset, guard_rc_expand,
# guard_rc_modules, guard_rc_services, guard_rc_offenders, guard_rc_forbidden, guard_hwprobe_loads,
# guard_devd_loaders, guard_rc_loaders) read the configuration of a tree as well: which service is enabled, and
# which module an enabled service loads by itself (a required_modules entry).  make-be.sh and check-be.sh use them
# for the clone, and the guard uses them (with GUARD_ROOT set) to name the loader it can see.  The rule is one list
# (GUARD_FORBID_RE) and one reader (guard_rcconf_pairs), so every caller reads the configuration the same way.
#
# Requirements for an entirely native FreeBSD test run:
#   - modules: no loaded kld FILE other than the kernel whose name contains "linux" (the Linuxulator linux.ko,
#     linux64.ko, linux_common.ko; LinuxKPI linuxkpi.ko, linuxkpi_video.ko; the optional NVIDIA bridges nvidia_linux.ko
#     and nvidia_modeset_linux.ko; any future one) or has a part that starts with lkpi, lindebugfs, linsysfs,
#     linprocfs, drm, dmabuf, ttm, amdgpu, radeonkms or i915kms (guard_layer_name); no module record of such a name
#     inside a loaded file other than the kernel; and the Linux ABI not in the kernel (sysctl compat.linux answers
#     only "unknown oid").  Module records compiled into the kernel file itself are not loaded files: the stock kernel
#     holds records such as uhub/usb_linux, lkpi_iic/iicbus, drm/lkpi_iicbb and pci/lkpi_mlx5_core_pci_table (the
#     2026-11-22 boot, tests/data/native-tools-env-before-*.kldstat).  They are listed (guard_env prints a "records"
#     line), never a failure.  What closes the gap they leave is guard_ko_native: a module to be loaded may not import
#     any symbol that LinuxKPI defines (guard_lkpi_imports), whatever its name;
#   - binaries: every file a row executes (from its ktrace: the image and the interpreters the kernel opened for each
#     execve, which covers a #! script's interpreter and the ELF run-time linker) is a FreeBSD-branded ELF, or a #!
#     script; a row that calls kldload or kldunload fails (the trace names a file id for kldunload, not a module).

# guard_work_default <effective uid> <program> <defaulted options>: root must not silently use root's home for these
# paths; the caller exits with this function's status.  Non-root and an explicitly set GB10_WORK keep the old default.
guard_work_default()
{
	[ "$1" = 0 ] && [ -z "${GB10_WORK:-}" ] || return 0
	echo "$2: running as root without GB10_WORK; set GB10_WORK or pass $3" >&2
	return 2
}

# guard_kld_names <kldstat -v file>: every file and module name of the listing, one per line
guard_kld_names()
{
	awk '
	/^Id Refs/ { next }
	/^[[:space:]]*[0-9]+[[:space:]]+[0-9]+[[:space:]]+0x/ { print $5; next }
	/^[[:space:]]+[0-9]+[[:space:]]+/ { print $2 }
	' "$1" 2> /dev/null
}

# guard_kld_files <kldstat -v file>: the file name of every loaded file (kldstat's Name column), in the order of the listing
guard_kld_files()
{
	awk '/^[[:space:]]*[0-9]+[[:space:]]+[0-9]+[[:space:]]+0x/ { print $5 }' "$1" 2> /dev/null
}

# guard_drv_load_sites <rc script>: what is wrong with the places that call drv_load, or the one word clean (a caller takes
# anything else, including no output at all, for a failure: a checker that did not run never passes).  The rows bt_row and wifi_row
# are the only place drv_load may be called.  Each is found by its definition (the name and () alone on a line, then { alone,
# and the first } alone on a line ends it); a call, or the word drv_load in code, anywhere else is reported whatever the
# layout of its line, and a layout this cannot classify (a definition missing or twice, a body that never ends, a { that is
# not alone on the line after the name) is reported as well, so an unreadable layout fails and is never passed.  Comment
# lines are skipped; the definition of drv_load itself is the one other place its name may appear.
guard_drv_load_sites()
{
	awk '
	/^[[:space:]]*#/ { next }
	expect_brace { expect_brace = 0; if ($0 != "{") bad = bad NR " (" fn " is not followed by a line holding only a brace) " }
	$0 == "bt_row()" || $0 == "wifi_row()" {
		if (inr) bad = bad NR " (" $0 " starts inside " fn ") "
		fn = $0; inr = 1; seen[$0]++; expect_brace = 1; next
	}
	inr && /^[A-Za-z_][A-Za-z_0-9]*\(\)/ { bad = bad NR " (a definition starts before the closing brace of " fn "; cannot classify) " }
	inr && /^[[:space:]]+}/ { bad = bad NR " (an indented closing brace inside " fn "; cannot classify) " }
	!inr && /^[A-Za-z_][A-Za-z_0-9]*\(\)([[:space:]]|$)/ && !/}/ { other = 1 }
	$0 == "drv_load()" { next }
	!inr && /(^|[^A-Za-z_0-9])drv_load([^A-Za-z_0-9]|$)/ { bad = bad NR " (call outside bt_row and wifi_row) " }
	!inr && !other && /^}/ { bad = bad NR " (stray closing brace outside any function; cannot classify) " }
	other && $0 == "}" { other = 0 }
	inr && $0 == "}" { inr = 0; fn = "" }
	END {
		if (inr) bad = bad "the body of " fn " has no closing brace alone on a line (cannot classify) "
		if (seen["bt_row()"] != 1) bad = bad "bt_row() is defined " seen["bt_row()"] + 0 " times (cannot classify) "
		if (seen["wifi_row()"] != 1) bad = bad "wifi_row() is defined " seen["wifi_row()"] + 0 " times (cannot classify) "
		print (bad == "" ? "clean" : bad)
	}' "$1"
}

# guard_layer_name <name>: succeeds when the name, or any /-separated part of a module record name, belongs to the
# Linux layer (the Linuxulator, LinuxKPI and its filesystems, and the drm-kmod drivers that run on LinuxKPI)
guard_layer_name()
{
	printf '%s\n' "$1" | grep -Eiq "$GUARD_LINUX_RE"
}

# The module names the kit refuses in a boot environment without the driver.  One list, used by the guard, by
# make-be.sh (which turns off the service that loads one) and by check-be.sh (which refuses a clone that has one):
# the Linux layer (the Linuxulator, LinuxKPI, the DRM modules and the KMS drivers) and the nvidia modules (the kit
# loads its own nvidia.ko, nothing else may).
GUARD_FORBID_RE='linux|(^|/)(lkpi|lindebugfs|linsysfs|linprocfs|drm|dmabuf|ttm|amdgpu|radeonkms|i915kms)|^nvidia'
# The Linux-layer names alone: the nvidia modules are not Linux-layer names, the kit loads its own nvidia.ko.
GUARD_LINUX_RE='linux|(^|/)(lkpi|lindebugfs|linsysfs|linprocfs|drm|dmabuf|ttm|amdgpu|radeonkms|i915kms)'
# The service that loads a driver without a required_modules entry: the hwprobe runs a probe that loads the KMS
# driver of the card it finds.  Its command "probe" loads nothing.  It is the only service the kit names.
GUARD_HWPROBE=cloudbsd_hwprobe

# guard_kld_deps <scratch dir> <module file>: the names of the modules this file depends on, one per line.  kldxref
# reads a directory, so the file is copied into one of its own.  A file that cannot be copied is an error (2).
guard_kld_deps()
{
	_gd=$1; _gf=$2
	rm -rf "$_gd"; mkdir -p "$_gd" 2> /dev/null || return 2
	cp "$_gf" "$_gd/" 2> /dev/null || return 2
	kldxref -d -v "$_gd" 2> /dev/null | sed -n 's/^[[:space:]]*depends on \([^.[:space:]]*\)\..*/\1/p' | sort -u
}

# guard_linux_modules <scratch dir> <module dir>...: the names (without .ko) of the modules of these directories that
# depend on the Linux layer, one per line.  devmatch loads a driver of its own when it sees the device of it (a Wi-Fi
# card in the host brings a LinuxKPI driver with it), so a module that pulls the Linux layer in has to be blocked in
# a boot environment without the driver.  The modules of the kit (nvidia*) are never named: the kit loads its own
# nvidia.ko and refuses every other one.
guard_linux_modules()
{
	_gd=$1; shift
	for _gdir in "$@"; do
		[ -d "$_gdir" ] || continue
		for _gko in "$_gdir"/*.ko; do
			[ -f "$_gko" ] || continue
			_gname=${_gko##*/}; _gname=${_gname%.ko}
			case $_gname in nvidia*) continue ;; esac
			for _gdep in $(guard_kld_deps "$_gd" "$_gko"); do
				if guard_layer_name "$_gdep"; then
					printf '%s\n' "$_gname"
					break
				fi
			done
		done
	done
	rm -rf "$_gd"
}

# The loader of a module is not always the loader list: an enabled rc.d service with a required_modules entry loads a
# module by itself (drm_ready loads amdgpu, and the base BE has it enabled), and a devd hotplug rule can start such a
# service (cloudbsd_hwprobe loads the KMS driver of the card it finds).  The helpers below read the rc.conf of a tree
# and the rc.d scripts of a tree, so make-be.sh (which turns such a service off in the clone), check-be.sh (which
# refuses a clone that still has one) and this guard (which names the loader it can see) all say the same thing.

# The one rule for the value of an assignment: a value in quotes is taken as it is; an unquoted one up to the
# first space, with the comment after it left out.  Every reader of a value uses it, so a value is read the
# same way everywhere: the rc.conf (guard_rcconf_pairs) and the defaults of a script
# (guard_rc_service_defaults) are read with the same function.
GUARD_RC_STRIP_AWK='
function strip(v) {
	if (substr(v, 1, 1) == "\"") {
		r = substr(v, 2); e = index(r, "\"")
		if (e > 0) return substr(r, 1, e - 1)
	}
	if (substr(v, 1, 1) == "\047") {
		r = substr(v, 2); e = index(r, "\047")
		if (e > 0) return substr(r, 1, e - 1)
	}
	sub(/[ \t]+#.*/, "", v); sub(/[ \t].*$/, "", v)
	return v
}
'

# guard_rcconf_pairs [<file> ...]: the assignments of the files, one "name<TAB>value" per line, in the order the
# files are given.  The value is read with the one rule (GUARD_RC_STRIP_AWK).  Every reader of an rc.conf value
# uses this one reader, so a value is read the same way everywhere (guard_rcconf_value, guard_rcconf_isset,
# guard_rc_expand).
guard_rcconf_pairs()
{
	awk "$GUARD_RC_STRIP_AWK"'
	{
		line = $0
		sub(/^[ \t]+/, "", line)
		if (line !~ /^[A-Za-z_][A-Za-z0-9_]*=/) next
		eq = index(line, "=")
		name = substr(line, 1, eq - 1)
		print name "\t" strip(substr(line, eq + 1))
	}
	' "$@" 2> /dev/null
}

# guard_rcconf_values <root> [<service>]: the assignments in effect for a service, in the order rc(8) reads them:
# /etc/rc.conf, /etc/rc.conf.local, /usr/local/etc/rc.conf, /usr/local/etc/rc.conf.local, then the file of the
# service itself (/etc/rc.conf.d/<service> and /usr/local/etc/rc.conf.d/<service>, which rc.subr reads last, so
# they win).  Only the file of the service is read from rc.conf.d: load_rc_config in rc.subr reads
# rc.conf.d/<name> for the service it loads and no other file of rc.conf.d.  One "name<TAB>value" per line.
guard_rcconf_values()
{
	_root=$1; _svc=$2
	for _f in "$_root/etc/rc.conf" "$_root/etc/rc.conf.local" "$_root/usr/local/etc/rc.conf" "$_root/usr/local/etc/rc.conf.local"; do
		[ -f "$_f" ] || continue
		guard_rcconf_pairs "$_f"
	done
	[ -n "$_svc" ] || return 0
	for _d in "$_root/etc/rc.conf.d" "$_root/usr/local/etc/rc.conf.d"; do
		[ -d "$_d" ] || continue
		if [ -f "$_d/$_svc" ]; then
			guard_rcconf_pairs "$_d/$_svc"
		elif [ -d "$_d/$_svc" ]; then
			for _g in $(find "$_d/$_svc" -type f 2> /dev/null | LC_ALL=C sort); do
				guard_rcconf_pairs "$_g"
			done
		fi
	done
}

# guard_rcconf_value <name>: the value of a variable; the last assignment wins.  The assignments come on standard
# input (guard_rcconf_pairs).
guard_rcconf_value()
{
	awk -F'\t' -v n="$1" '$1 == n { v = $2 } END { print v }'
}

# guard_rcconf_isset <name>: succeeds when the variable is set (it may be set to nothing).  The assignments come on
# standard input (guard_rcconf_pairs).
guard_rcconf_isset()
{
	awk -F'\t' -v n="$1" '$1 == n { f = 1 } END { exit f ? 0 : 1 }'
}

# guard_rc_service_defaults <rc script>: the assignments the script itself makes, one "name<TAB>value" per line:
# the ": ${var:=default}" idiom (the first one wins, as in the shell) and the plain assignments.  The name of the
# script, its rcvar and its module list are left out: they are not configuration.  rc(8) reads the script before the
# rc.conf of the service, so these values are the ones the rc.conf overrides.  The value is read with the one rule
# (GUARD_RC_STRIP_AWK), the rule the rc.conf is read with.
guard_rc_service_defaults()
{
	awk "$GUARD_RC_STRIP_AWK"'
	{
		line = $0
		sub(/^[ \t]+/, "", line)
		# the ": ${var:=default}" idiom: the default of a variable that is not set yet
		if (match(line, /:[[:space:]]*"?\$[{][A-Za-z_][A-Za-z0-9_]*(:=|=)[^}]*[}]"?/)) {
			s = substr(line, RSTART, RLENGTH)
			sub(/^:?[[:space:]]*"?\$[{]/, "", s)
			sub(/[}]"?$/, "", s)
			p = index(s, ":=")
			if (p > 0) { name = substr(s, 1, p - 1); val = substr(s, p + 2) }
			else { p = index(s, "="); name = substr(s, 1, p - 1); val = substr(s, p + 1) }
			if (!(name in seen)) { seen[name] = 1; print name "\t" strip(val) }
			next
		}
		# a plain assignment
		if (line !~ /^[A-Za-z_][A-Za-z0-9_]*=/) next
		eq = index(line, "=")
		name = substr(line, 1, eq - 1)
		if (name == "required_modules" || name == "name" || name == "rcvar") next
		print name "\t" strip(substr(line, eq + 1))
	}
	' "$1" 2> /dev/null
}

# guard_rc_values <root> <service>: the values in effect for a service: the ones the script itself sets (its
# defaults) and then the ones of the rc.conf of the tree, the rc.conf.d file of the service last.  rc(8) reads the
# script before the rc.conf, so the rc.conf wins.  One "name<TAB>value" per line.
guard_rc_values()
{
	_root=$1; _svc=$2
	_s=
	for _d in "$_root/etc/rc.d" "$_root/usr/local/etc/rc.d"; do
		if [ -f "$_d/$_svc" ]; then _s=$_d/$_svc; break; fi
	done
	[ -z "$_s" ] || guard_rc_service_defaults "$_s"
	guard_rcconf_values "$_root" "$_svc"
}

# guard_rc_expand <raw string> [<value of required_modules so far>]: the string with its ${var}, ${var:-default},
# ${var-default}, ${var:=default}, ${var=default}, ${var:+word} and $var references expanded; the assignments come on
# standard input (guard_rcconf_pairs).  A variable that is not set is different from one that is set to nothing:
# ${var-default} and ${var=default} take the default when the variable is not set, ${var:-default} and
# ${var:=default} when it is empty or not set.
guard_rc_expand()
{
	awk -F'\t' -v raw="$1" -v acc="${2:-}" '
	function val(n) {
		if (n == "required_modules") return acc
		return (n in V) ? V[n] : ""
	}
	function isset(n) {
		if (n == "required_modules") return (acc != "")
		return (n in V)
	}
	function expand(inner,   p, op, rest, name, v, has) {
		op = ""; rest = ""
		p = index(inner, ":-")
		if (p > 0) { op = ":-"; rest = substr(inner, p + 2) }
		else {
			p = index(inner, ":=")
			if (p > 0) { op = ":="; rest = substr(inner, p + 2) }
			else {
				p = index(inner, ":+")
				if (p > 0) { op = ":+"; rest = substr(inner, p + 2) }
				else {
					p = index(inner, "-")
					if (p > 1) { op = "-"; rest = substr(inner, p + 1) }
					else {
						p = index(inner, "=")
						if (p > 1) { op = "="; rest = substr(inner, p + 1) }
					}
				}
			}
		}
		name = (op == "") ? inner : substr(inner, 1, p - 1)
		v = val(name)
		has = isset(name)
		if (op == "") return v
		if (op == ":-" || op == ":=") return (v == "") ? rest : v
		if (op == ":+") return (v == "") ? "" : rest
		if (op == "-" || op == "=") return has ? v : rest
		return v
	}
	{
		V[$1] = $2
	}
	END {
		s = raw
		if (substr(s, 1, 1) == "\"" && substr(s, length(s), 1) == "\"") s = substr(s, 2, length(s) - 2)
		else if (substr(s, 1, 1) == "\047" && substr(s, length(s), 1) == "\047") s = substr(s, 2, length(s) - 2)
		out = ""; i = 1; n = length(s)
		while (i <= n) {
			c = substr(s, i, 1)
			if (c == "$" && i < n) {
				j = i + 1
				if (substr(s, j, 1) == "{") {
					k = index(substr(s, j), "}")
					if (k > 0) {
						out = out expand(substr(s, j + 1, k - 2))
						i = j + k
						continue
					}
				}
				if (match(substr(s, j), /^[A-Za-z_][A-Za-z0-9_]*/)) {
					out = out val(substr(s, j, RLENGTH))
					i = j + RLENGTH
					continue
				}
			}
			out = out c
			i++
		}
		print out
	}
	'
}

# guard_rc_refs <raw string>: the variable references of the string, one "<name>|<bare|op>" per line.  A bare
# reference ($var or ${var}) needs the variable to be set; a reference with an operator (${var:-x} and the like)
# takes its default when it is not set, so it does not.
guard_rc_refs()
{
	printf '%s' "$1" | awk '
	function split_ref(inner,   p, nm) {
		p = index(inner, ":-")
		if (p == 0) p = index(inner, ":=")
		if (p == 0) p = index(inner, ":+")
		if (p == 0) { p = index(inner, "-"); if (p <= 1) p = 0 }
		if (p == 0) { p = index(inner, "="); if (p <= 1) p = 0 }
		if (p == 0) { nm = inner; kind = "bare" }
		else {
			nm = substr(inner, 1, p - 1)
			kind = "op"
			if (index(inner, ":-") || index(inner, ":=") || index(inner, ":+")) kind = "op"
		}
		return nm "|" kind
	}
	{
		s = $0; n = length(s); i = 1
		while (i <= n) {
			c = substr(s, i, 1)
			if (c == "$" && i < n) {
				j = i + 1
				if (substr(s, j, 1) == "{") {
					k = index(substr(s, j), "}")
					if (k > 0) {
						print split_ref(substr(s, j + 1, k - 2))
						i = j + k
						continue
					}
				}
				if (match(substr(s, j), /^[A-Za-z_][A-Za-z0-9_]*/)) {
					print substr(s, j, RLENGTH) "|bare"
					i = j + RLENGTH
					continue
				}
			}
			i++
		}
	}
	'
}

# guard_rc_service_raw <rc script>: the raw required_modules assignments of an rc script, one per line
guard_rc_service_raw()
{
	grep -E '^[[:space:]]*required_modules=' "$1" 2> /dev/null | sed -e 's/^[[:space:]]*required_modules=//' -e 's/;.*$//' -e 's/[[:space:]]*$//'
}

# guard_rc_service_name <rc script>: the name of the script (its name= line)
guard_rc_service_name()
{
	sed -n 's/^[[:space:]]*name=//p' "$1" 2> /dev/null | head -1 | sed -e 's/^"//' -e 's/"$//' -e "s/^'//" -e "s/'\$//" -e 's/[[:space:]]*#.*$//' -e 's/[[:space:]]*$//'
}

# guard_rc_service_rcvar <rc script> [<name of the script>]: the rcvar of the script, or nothing when it cannot be
# read.  The common idiom "rcvar=${name}_enable" is resolved with the name of the script.
guard_rc_service_rcvar()
{
	_s=$1; _n=${2:-}
	_rv=$(sed -n 's/^[[:space:]]*rcvar=//p' "$_s" 2> /dev/null | head -1)
	_rv=$(printf '%s' "$_rv" | sed -e 's/^"//' -e 's/"$//' -e "s/^'//" -e "s/'\$//" -e 's/[[:space:]]*#.*$//' -e 's/[[:space:]]*$//')
	[ -n "$_n" ] || { printf '%s' "$_rv"; return 0; }
	_rv=$(printf '%s' "$_rv" | awk -v n="$_n" '{ gsub(/[$][{]name[}]/, n); gsub(/[$]name/, n); print }')
	case $_rv in
	[A-Za-z_][A-Za-z0-9_]*) printf '%s' "$_rv" ;;
	*) printf '' ;;
	esac
}

# guard_rc_modules <raw>: the modules of a required_modules entry, expanded with the values in effect for the
# service (the values come on standard input, as for guard_rc_expand).  The entry may be more than one line: the
# modules of the lines are accumulated, as rc(8) reads them.  Prints the modules and returns 0; prints nothing and
# returns 1 when the modules cannot be read: a variable the entry names without an operator is not set, or a
# reference is left after the expansion.  A service whose modules cannot be read is a service that is not known.
guard_rc_modules()
{
	_raw=$1
	_vals=$(cat)
	_acc=; _unknown=
	while IFS= read -r _r; do
		[ -n "$_r" ] || continue
		# every variable the entry names without an operator must be set, or the modules are unknown
		while IFS='|' read -r _rn _rk; do
			[ "$_rk" = bare ] || continue
			[ "$_rn" = required_modules ] && continue
			printf '%s\n' "$_vals" | guard_rcconf_isset "$_rn" || _unknown=1
		done <<EOF
$(guard_rc_refs "$_r")
EOF
		_exp=$(printf '%s\n' "$_vals" | guard_rc_expand "$_r" "$_acc")
		case $_exp in
		*'$'*) _unknown=1 ;;
		esac
		_acc="$_acc $_exp"
	done <<EOF
$_raw
EOF
	[ -z "$_unknown" ] || return 1
	printf '%s' "$_acc" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//'
}

# guard_rc_services <root>: one line per rc script of the tree that has a required_modules entry:
# "<service>|<rcvar>|<state>|<modules>".
#   - the rcvar of the script is read from its rcvar= line; the common "rcvar=${name}_enable" idiom is resolved with
#     the name= of the script;
#   - the modules of the entry are expanded with the values of the script (its own defaults) and of the rc.conf of
#     the tree, the rc.conf.d file of the service last;
#   - the state of the service is yes when it is enabled, no when it is disabled, unknown when the enable state
#     cannot be read (the script has no rcvar: devd starts such a service per device) and unreadable when the
#     modules cannot be read (the entry names a variable that is not set).  A service that is not read is a service
#     that is not known: the caller must refuse it, not ignore it.
guard_rc_services()
{
	_root=$1
	for _d in "$_root/etc/rc.d" "$_root/usr/local/etc/rc.d"; do
		[ -d "$_d" ] || continue
		for _s in "$_d"/*; do
			[ -f "$_s" ] || continue
			_svc=${_s##*/}
			_raw=$(guard_rc_service_raw "$_s")
			[ -n "$_raw" ] || continue
			_name=$(guard_rc_service_name "$_s")
			_rv=$(guard_rc_service_rcvar "$_s" "$_name")
			_vals=$(guard_rc_values "$_root" "$_svc")
			if ! _mods=$(printf '%s\n' "$_vals" | guard_rc_modules "$_raw"); then
				# the modules cannot be read: the caller must refuse the service
				printf '%s|%s|unreadable|%s\n' "$_svc" "$_rv" "$_raw"
				continue
			fi
			if [ -z "$_rv" ]; then
				# the enable state cannot be read: the service has no rcvar
				printf '%s|?|unknown|%s\n' "$_svc" "$_mods"
				continue
			fi
			_rcval=$(printf '%s\n' "$_vals" | guard_rcconf_value "$_rv")
			case $_rcval in [Yy][Ee][Ss]) _en=yes ;; *) _en=no ;; esac
			printf '%s|%s|%s|%s\n' "$_svc" "$_rv" "$_en" "$_mods"
		done
	done
}

# guard_rc_forbidden <modules> <regex>: the modules that match the regex, one per line (a path and the .ko suffix are
# stripped first: /boot/kernel/amdgpu.ko is amdgpu)
guard_rc_forbidden()
{
	printf '%s\n' "$1" | tr ' ' '\n' | grep -v '^$' | while IFS= read -r _m; do
		_b=${_m##*/}; _b=${_b%.ko}
		printf '%s\n' "$_b" | grep -Eiq "$2" && printf '%s\n' "$_m"
	done
}

# guard_rc_offenders <root> [<regex>]: the rc.d services of the tree that load a forbidden module by themselves, one
# per line: "<service>|<rcvar>|<modules>".  A service whose modules could not be read is a line of its own:
# "<service>|?|unknown|<raw modules>": the caller must refuse it, not ignore it (a service that is not read is a
# service that is not known).  A service whose enable state could not be read (its script has no rcvar: devd starts
# it per device) cannot be turned off, so it is an offender only when the modules it loads are forbidden; it is then
# a line of its own too: "<service>|?|unknown-enable|<modules>".
guard_rc_offenders()
{
	_root=$1; _re=${2:-$GUARD_FORBID_RE}
	guard_rc_services "$_root" | while IFS='|' read -r _svc _rcvar _en _mods; do
		case $_en in
		unreadable)
			# the modules cannot be read: the caller must refuse the service
			printf '%s|?|unknown|%s\n' "$_svc" "$_mods"
			continue
			;;
		unknown)
			# the enable state cannot be read, so the service may run: it is an offender only when the modules
			# it loads are forbidden.  One that loads no forbidden driver is skipped like any other.
			_bad=$(guard_rc_forbidden "$_mods" "$_re" | tr '\n' ' ')
			[ -z "$_bad" ] || printf '%s|?|unknown-enable|%s\n' "$_svc" "${_bad% }"
			continue
			;;
		esac
		[ "$_en" = yes ] || continue
		_bad=$(guard_rc_forbidden "$_mods" "$_re" | tr '\n' ' ')
		[ -z "$_bad" ] || printf '%s|%s|%s\n' "$_svc" "$_rcvar" "${_bad% }"
	done
}

# guard_hwprobe_loads <root>: the hwprobe service loads the KMS driver of the card it finds, unless its command is
# "probe" (the Server command, which only writes the report).  Its loading is not through a required_modules entry,
# so it is a rule of its own.  Prints "<service>|<command>" and succeeds when it would load a driver.
guard_hwprobe_loads()
{
	_root=$1
	_s=
	for _d in "$_root/etc/rc.d" "$_root/usr/local/etc/rc.d"; do
		if [ -f "$_d/$GUARD_HWPROBE" ]; then _s=$_d/$GUARD_HWPROBE; break; fi
	done
	[ -n "$_s" ] || return 1
	_vals=$(guard_rc_values "$_root" "$GUARD_HWPROBE")
	_en=$(printf '%s\n' "$_vals" | guard_rcconf_value "${GUARD_HWPROBE}_enable")
	case $_en in [Yy][Ee][Ss]) ;; *) return 1 ;; esac
	_cmd=$(printf '%s\n' "$_vals" | guard_rcconf_value "${GUARD_HWPROBE}_command")
	case $_cmd in probe) return 1 ;; esac
	printf '%s|%s\n' "$GUARD_HWPROBE" "${_cmd:-apply}"
	return 0
}

# guard_devd_loaders <root> [<regex>]: the devd rules of the tree that load a driver by themselves, one per line:
# "<file>|kldloads <module>" for a rule that loads a module by itself, "<file>|starts <service>" for a rule that
# starts the hwprobe (which loads the KMS driver of the card it finds), and "<file>|starts <service>
# (required_modules <modules>)" for a rule that starts a service which loads a driver by itself.  A rule that starts
# a service is a loader whether the service is enabled or not: service X onestart runs it even when its rcvar is NO.
guard_devd_loaders()
{
	_root=$1; _re=${2:-$GUARD_FORBID_RE}
	_dload=$(guard_rc_services "$_root" | while IFS='|' read -r _s4 _rv4 _en4 _m4; do
		case $_en4 in
		unknown|unreadable) continue ;;
		esac
		_b4=$(guard_rc_forbidden "$_m4" "$_re" | tr '\n' ' ')
		[ -z "$_b4" ] || printf '%s|%s\n' "$_s4" "${_b4% }"
	done)
	for _d in "$_root/etc/devd" "$_root/usr/local/etc/devd"; do
		[ -d "$_d" ] || continue
		for _c in "$_d"/*.conf; do
			[ -f "$_c" ] || continue
			grep -Eio 'kldload[[:space:]]+[^"'"'"';]*' "$_c" 2> /dev/null | while IFS= read -r _kl; do
				_kl=${_kl#* }
				for _w in $_kl; do
					case $_w in -*) continue ;; esac
					_b=${_w##*/}; _b=${_b%.ko}
					printf '%s\n' "$_b" | grep -Eiq "$_re" && printf '%s|kldloads %s\n' "${_c##*/}" "$_w"
				done
			done
			grep -E '^[[:space:]]*action[[:space:]]' "$_c" 2> /dev/null |
				sed -n 's/.*service[[:space:]]\{1,\}\([A-Za-z_][A-Za-z0-9_]*\).*/\1/p' | sort -u |
				while IFS= read -r _svc2; do
					# the hwprobe loads a driver through the probe it runs, not through a required_modules entry
					if [ "$_svc2" = "$GUARD_HWPROBE" ]; then
						guard_hwprobe_loads "$_root" > /dev/null && printf '%s|starts %s\n' "${_c##*/}" "$_svc2"
						continue
					fi
					# a rule that starts a service which loads a driver by itself: service X onestart runs it even
					# when its rcvar is NO, so the rule is a loader whether the service is enabled or not
					printf '%s\n' "$_dload" | while IFS='|' read -r _s5 _m5; do
						[ "$_s5" = "$_svc2" ] || continue
						printf '%s|starts %s (required_modules %s)\n' "${_c##*/}" "$_s5" "$_m5"
					done
				done
		done
	done
}

# guard_rc_loaders <root> [<regex>]: the loaders of a tree that can load a forbidden module by themselves, one per
# line: "kld_list <module>", "rc.d service <service> (required_modules <modules>)" and "devd rule <file> starts
# <service>" (or "devd rule <file> kldloads <module>").  The devd rules are read by guard_devd_loaders, the one
# reader of them, so the guard, make-be.sh and check-be.sh name the same rules.
guard_rc_loaders()
{
	_root=$1; _re=${2:-$GUARD_FORBID_RE}
	_vals=$(guard_rcconf_values "$_root" "")
	_kl=$(printf '%s\n' "$_vals" | guard_rcconf_value kld_list)
	_ifs=$IFS; IFS=' '
	for _m in $_kl; do
		_bad=$(guard_rc_forbidden "$_m" "$_re")
		[ -z "$_bad" ] || printf 'kld_list %s\n' "$_bad"
	done
	IFS=$_ifs
	guard_rc_offenders "$_root" "$_re" | while IFS='|' read -r _svc _rcvar _mods; do
		case $_mods in
		unknown-enable\|*)
			# the enable state of the service cannot be read, but the modules it loads are forbidden: it is a
			# loader whatever its rcvar says
			printf 'rc.d service %s (required_modules %s)\n' "$_svc" "${_mods#unknown-enable|}"
			continue
			;;
		esac
		[ "$_rcvar" = '?' ] && continue
		printf 'rc.d service %s (required_modules %s)\n' "$_svc" "$_mods"
	done
	guard_devd_loaders "$_root" "$_re" | while IFS='|' read -r _df _dw; do
		[ -n "$_df" ] || continue
		printf 'devd rule %s %s\n' "$_df" "$_dw"
	done
}

# guard_env <kldstat -v file> <kldstat exit status> <sysctl answer file> <sysctl exit status> [<required file>...]
# The required files are the positive control: the listing must name each of them (kernel, and nvidia.ko once the
# kit loaded it), or it is not a real listing.  Prints the result line, then a line "records <list>" of the
# Linux-layer module records compiled into the kernel file (the caller reports them as info).  With GUARD_ROOT set to
# the root of the running system, the failure names the loader it can see (guard_rc_loaders).
guard_env()
{
	_kf=$1; _ks=$2; _sf=$3; _ss=$4; shift 4
	if [ "$_ks" != 0 ]; then echo "error kldstat -v exited $_ks: the module list could not be read"; return 2; fi
	if [ ! -s "$_kf" ]; then echo "error kldstat -v printed nothing: the module list could not be read"; return 2; fi
	for _req in kernel "$@"; do
		if ! awk -v r="$_req" '/^[[:space:]]*[0-9]+[[:space:]]+[0-9]+[[:space:]]+0x/ && $5 == r { f = 1 } END { exit f ? 0 : 1 }' "$_kf"; then
			echo "error the kldstat -v listing does not name $_req (positive control): it is not a complete listing"
			return 2
		fi
	done
	# file|name for every file (record "F") and every module record ("M"), the file it lies in first
	_recs=$(awk '
	/^[[:space:]]*[0-9]+[[:space:]]+[0-9]+[[:space:]]+0x/ { f = $5; print "F|" f "|" f; next }
	/^[[:space:]]+[0-9]+[[:space:]]+/ && f != "" { print "M|" f "|" $2 }
	' "$_kf")
	_badf=; _badm=; _krec=
	_oifs=$IFS; IFS='
'
	for _r in $_recs; do
		_t=${_r%%|*}; _rest=${_r#*|}; _file=${_rest%%|*}; _name=${_rest#*|}

		guard_layer_name "$_name" || continue
		if [ "$_file" = kernel ]; then
			[ "$_t" = M ] && _krec="$_krec $_name"
		elif [ "$_t" = F ]; then
			_badf="$_badf $_name"
		else
			_badm="$_badm $_file:$_name"
		fi
	done
	IFS=$_oifs
	_krec=${_krec# }
	if [ -n "$_badf" ] || [ -n "$_badm" ]; then
		# the cause comes first: the loader it can see (an enabled rc.d service with a required_modules entry, a
		# devd hotplug rule, the loader list) and the pointer at check-be.sh, which names the service and the module.
		# A loader that cannot be seen is not guessed: nothing is named but the pointer.
		_loaders=
		if [ -n "${GUARD_ROOT:-}" ]; then
			_loaders=$(guard_rc_loaders "$GUARD_ROOT" 2> /dev/null | tr '\n' ';')
			_loaders=${_loaders%;}
		fi
		if [ -n "$_loaders" ]; then
			_why="run check-be.sh on the clone to see every loader; loaded by $_loaders"
		else
			_why="no loader found in rc.conf, rc.d or devd; check loader.conf and devmatch, and run check-be.sh on the clone"
		fi
		echo "fail loaded Linux-layer files: $_why; the Linux-layer files are:${_badf:- none}; the Linux-layer module records in loaded files are:${_badm:- none}"
		echo "records $_krec"
		return 1
	fi
	if [ "$_ss" = 0 ]; then
		echo "fail sysctl compat.linux answers ($(head -c 120 "$_sf" | tr '\n' ' ')): the Linux ABI is present (compiled into the kernel, or loaded); boot a kernel without COMPAT_LINUX"
		echo "records $_krec"
		return 1
	fi
	if ! grep -q 'unknown oid' "$_sf" 2> /dev/null; then
		echo "error sysctl compat.linux failed (exit $_ss) without unknown oid: $(head -c 120 "$_sf" | tr '\n' ' '): the probe could not look; run it as root"
		echo "records $_krec"
		return 2
	fi
	echo "pass no Linux-layer file is loaded and compat.linux is an unknown oid; Linux-layer module records compiled into the kernel (not loaded files): ${_krec:-none}"
	echo "records $_krec"
	return 0
}

# guard_lkpi_imports <ko> <LinuxKPI module>...: the undefined symbols of the module that a LinuxKPI module defines
# (nm -u against nm -g --defined-only), the linker-set bounds __start_set_* and __stop_set_* left out (every module
# has them).  This catches a call into LinuxKPI by any name (idr_alloc, kasprintf), with or without a MODULE_DEPEND:
# the kernel may carry LinuxKPI built in.  No LinuxKPI module given, or one nm cannot read, is an error.
guard_lkpi_imports()
{
	_ko=$1; shift
	[ $# -gt 0 ] || { echo "error no LinuxKPI module to compare $_ko with (linuxkpi.ko beside the kernel)"; return 2; }
	_def=
	for _m in "$@"; do
		_o=$(nm -g --defined-only "$_m" 2> /dev/null) && [ -n "$_o" ] || { echo "error nm could not read the symbols of $_m"; return 2; }
		_def="$_def
$(printf '%s\n' "$_o" | awk 'NF >= 3 { print $3 }')"
	done
	_und=$(nm -u "$_ko" 2> /dev/null) && [ -n "$_und" ] || { echo "error nm -u could not read $_ko"; return 2; }
	_hit=$( { printf '%s\n' "$_def" | sort -u; printf '%s\n' "$_und" | awk '{ print $NF }' | sort -u; } | sort | uniq -d | grep -Ev '^__(start|stop)_set_' | tr '\n' ' ')
	if [ -n "$_hit" ]; then echo "fail ${_ko##*/} imports symbols LinuxKPI defines: ${_hit% }"; return 1; fi
	echo "pass ${_ko##*/} imports nothing LinuxKPI defines (compared with $*)"
	return 0
}

# guard_ko_native <ko> <scratch dir> <LinuxKPI module>...: the module declares no dependency on the Linux layer
# (kldxref -d -v, guard_layer_name), has no undefined linux_, lkpi_ or linuxkpi_ symbol (guard_undef) and imports
# nothing a LinuxKPI module defines (guard_lkpi_imports).  The positive control for kldxref is the module record of
# the file itself ("module <name>"): without it kldxref did not read the file, an error.  No dependency is a pass.
guard_ko_native()
{
	_k=$1; _sd=$2; shift 2
	case $_sd in */kodep) ;; *) echo "error the scratch directory $_sd must end in /kodep (it is removed)"; return 2 ;; esac
	rm -rf "$_sd"; mkdir -p "$_sd" && cp "$_k" "$_sd/" || { echo "error $_k could not be copied to $_sd for kldxref"; return 2; }
	kldxref -d -v "$_sd" > "$_sd.out" 2>&1; _xs=$?
	rm -rf "$_sd"
	if [ "$_xs" != 0 ] || ! grep -q '^[[:space:]]*module ' "$_sd.out"; then
		echo "error kldxref -d -v exited $_xs and printed no module record for $_k: $(head -c 160 "$_sd.out" | tr '\n' ' ')"
		rm -f "$_sd.out"; return 2
	fi
	_d=$(sed -n 's/^[[:space:]]*depends on \([^.[:space:]]*\)\..*/\1/p' "$_sd.out" | sort -u | tr '\n' ' ')
	rm -f "$_sd.out"
	_bad=
	for _x in $_d; do if guard_layer_name "$_x"; then _bad="$_bad $_x"; fi; done
	if [ -n "$_bad" ]; then echo "fail ${_k##*/} depends on$_bad: it needs the Linux layer; build nvidia.ko and nvidia-modeset.ko without Linux dependencies and stage them with -m"; return 1; fi
	_ul=$(guard_undef "$_k"); _us=$?
	[ "$_us" = 0 ] || { echo "$_ul"; return "$_us"; }
	_ll=$(guard_lkpi_imports "$_k" "$@"); _ls=$?
	[ "$_ls" = 0 ] || { echo "$_ll"; return "$_ls"; }
	echo "pass ${_k##*/} depends only on ${_d:-nothing}, has no undefined Linux or LinuxKPI symbol, and imports nothing LinuxKPI defines"
	return 0
}

# guard_ko_linker <ko>: a kernel module is linked by the base LLD.  A module linked by binutils' GNU ld builds and does
# not load (no .gnu.hash), so the linker stamp in .comment is the check; a kernel module has OS/ABI System V and no
# FreeBSD brand, so guard_brand is not asked about it.  pass, or fail/error with a reason (status 1 / 2).
guard_ko_linker()
{
	if [ ! -r "$1" ]; then echo "error $1 cannot be read"; return 2; fi
	_cm=$(readelf -p .comment "$1" 2> /dev/null) || { echo "error readelf could not read the .comment section of $1: it is not an ELF file or has no .comment"; return 2; }
	case $_cm in
	*"Linker: LLD"*) echo "pass ${1##*/} was linked by LLD"; return 0 ;;
	*) echo "fail ${1##*/} has no 'Linker: LLD' stamp: link kernel modules with /usr/bin/ld (base LLD), not binutils' ld"; return 1 ;;
	esac
}

# A loader.conf value is a kenv string, and the kernel ignores one longer than KENV_MVALLEN - 1 bytes with a warning
# ("too long kenv string, ignoring ...").  Twenty of the twenty-four the Ampere Altra host test boots lost their devmatch_blocklist
# kenv that way (the list is 164 bytes before a module of the clone is added).
GUARD_KENV_VALUE_MAX=127

# guard_kenv_fit <max> <word>...: the longest leading run of the words that fits in <max> bytes, joined by blanks
guard_kenv_fit()
{
	_kmax=$1; shift; _kout=
	for _kw in "$@"; do
		_kcand=${_kout:+$_kout }$_kw
		[ ${#_kcand} -le "$_kmax" ] || break
		_kout=$_kcand
	done
	printf '%s\n' "$_kout"
}

# guard_kenv_toolong <loader.conf file>...: status 0 and one "<file>: <name> is <n> bytes" line per assignment whose
# value is longer than GUARD_KENV_VALUE_MAX (a quoted value counts without its quotes); status 1 when none is; 2 when a
# file cannot be read
guard_kenv_toolong()
{
	_kfound=1
	for _kf in "$@"; do
		[ -r "$_kf" ] || { echo "$_kf cannot be read"; return 2; }
		_kl=$(sed -e :a -e '/\\$/N; s/\\\n//; ta' "$_kf" | grep -v '^[[:space:]]*#' | awk -v f="$_kf" -v m="$GUARD_KENV_VALUE_MAX" '
			/=/ { n = index($0, "="); name = substr($0, 1, n - 1); v = substr($0, n + 1)
			      gsub(/^[ \t]+|[ \t]+$/, "", name); sub(/^"/, "", v); sub(/"[ \t]*$/, "", v)
			      if (length(v) > m) printf "%s: %s is %d bytes\n", f, name, length(v) }')
		if [ -n "$_kl" ]; then printf '%s\n' "$_kl"; _kfound=0; fi
	done
	return $_kfound
}

# The GB10.  Its GPU sits behind an SMMU that FreeBSD leaves in global bypass, and gb10smmu.ko programs
# that SMMU before nvidia.ko loads.  Whether the machine is a GB10 is read from its PCI ids when the kit runs; no
# option makes a machine a GB10.  gb10smmu.ko and the in-kernel SMMU driver (GENERIC-IOMMU, hw.iommu.dma=1) would both
# program the same SMMU, so the kit refuses to combine them.
GUARD_GB10_VENDOR=0x10de
GUARD_GB10_DEVICE=0x2e12
GUARD_IOMMU_KERNEL_DIR=kernel.iommu
GUARD_IOMMU_DMA_ON=1
# gb10smmu(4): the loader variable gb10smmu.mode is required; 1 is the trap mode, 2 the identity mode, "the mode the
# GB10 needs" for driver bring-up.  Without it the module refuses to attach (MOD_LOAD error 22).
GUARD_GB10SMMU_MODE_IDENTITY=2

# guard_is_gb10: status 0 when pciconf -l lists a device with the GB10 ids, 1 when it lists devices and none is one,
# 2 (and a reason on standard output) when the list could not be read or is empty: a machine whose PCI ids cannot be
# read is not known to be anything, and the caller loads nothing
guard_is_gb10()
{
	_pl=$(pciconf -l 2> /dev/null); _ps=$?
	if [ "$_ps" != 0 ] || [ -z "$_pl" ]; then echo "pciconf -l exited $_ps and listed no device: the PCI ids of this machine are unknown"; return 2; fi
	printf '%s\n' "$_pl" | grep -Eq "vendor=$GUARD_GB10_VENDOR device=$GUARD_GB10_DEVICE( |	|$)"
}

# guard_iommu_conflict <kern.bootfile>: status 0 and the reason on standard output when this boot uses the in-kernel
# IOMMU (a kernel booted from the directory kernel.iommu, or hw.iommu.dma=1); status 1 when it does not; status 2 and
# a reason when it cannot be told (no boot file, or a sysctl that failed for another reason than "unknown oid", which
# is what a kernel without the IOMMU driver answers)
guard_iommu_conflict()
{
	[ -n "$1" ] || { echo "kern.bootfile is empty: the kernel directory is unknown"; return 2; }
	_kdir=$(basename "$(dirname "$1")")
	if [ "$_kdir" = "$GUARD_IOMMU_KERNEL_DIR" ]; then echo "the kernel was booted from $_kdir (the in-kernel IOMMU)"; return 0; fi
	_dma=$(sysctl -n hw.iommu.dma 2>&1); _ds=$?
	if [ "$_ds" != 0 ]; then
		case $_dma in
		*"unknown oid"*) return 1 ;;
		*) echo "sysctl hw.iommu.dma exited $_ds: $_dma"; return 2 ;;
		esac
	fi
	if [ "$_dma" = "$GUARD_IOMMU_DMA_ON" ]; then echo "hw.iommu.dma=$GUARD_IOMMU_DMA_ON (the in-kernel IOMMU maps DMA)"; return 0; fi
	return 1
}

# guard_loader_iommu <loader.conf file>: status 0 and the reason when the file selects the in-kernel IOMMU (the
# kernel kernel.iommu, as "kernel.iommu", "/boot/kernel.iommu" or "kernel.iommu/kernel", or hw.iommu.dma set to 1),
# quoted or not; comments are not read.  An unreadable file is status 2 and a reason.
guard_loader_iommu()
{
	[ -r "$1" ] || { echo "$1 cannot be read"; return 2; }
	_lc=$(sed -e :a -e '/\\$/N; s/\\\n//; ta' "$1" 2> /dev/null | grep -v '^[[:space:]]*#')
	_kre=$(printf '%s' "$GUARD_IOMMU_KERNEL_DIR" | sed 's/\./\\./g')
	if printf '%s\n' "$_lc" | grep -Eq "^[[:space:]]*kernel[[:space:]]*=[[:space:]]*\"?(/boot/)?$_kre(/kernel)?\"?[[:space:]]*$"; then echo "$1 selects the kernel $GUARD_IOMMU_KERNEL_DIR"; return 0; fi
	if printf '%s\n' "$_lc" | grep -Eq "^[[:space:]]*hw\\.iommu\\.dma[[:space:]]*=[[:space:]]*\"?$GUARD_IOMMU_DMA_ON\"?[[:space:]]*$"; then echo "$1 sets hw.iommu.dma=$GUARD_IOMMU_DMA_ON"; return 0; fi
	return 1
}

# guard_env_delta <kldstat -v before> <kldstat -v after>: names in the second listing that the first does not have
guard_env_delta()
{
	guard_kld_names "$1" | sort -u > "$2.names-before"
	guard_kld_names "$2" | sort -u > "$2.names-after"
	_new=$(comm -13 "$2.names-before" "$2.names-after" | tr '\n' ' ')
	rm -f "$2.names-before" "$2.names-after"
	if [ -n "$_new" ]; then echo "fail modules appeared during the row: ${_new% }"; return 1; fi
	echo "pass no module appeared during the row"
	return 0
}

# guard_brand <path>: a FreeBSD-branded ELF, or a #! script; anything else fails, an unreadable file is an error
guard_brand()
{
	if [ ! -r "$1" ]; then echo "error $1 cannot be read"; return 2; fi
	_magic=$(head -c 4 "$1" | od -An -tx1 | tr -d ' \n')
	case $_magic in
	7f454c46)
		_b=$(brandelf "$1" 2>&1 | sed -n "s/.* is of brand '\([^']*\)'.*/\1/p")
		if [ "$_b" = FreeBSD ]; then echo "pass $1 is a FreeBSD-branded ELF"; return 0; fi
		# an ELF with no OS/ABI byte is still FreeBSD when it carries the FreeBSD ABI note
		if [ "$_b" = SVR4 ] && readelf -n "$1" 2> /dev/null | grep -q 'FreeBSD.*NT_FREEBSD_ABI_TAG'; then
			echo "pass $1 is an ELF with the FreeBSD ABI note"; return 0
		fi
		echo "fail $1 is an ELF of brand '${_b:-unknown}', not FreeBSD"
		return 1 ;;
	2321*)
		echo "pass $1 is a #! script (its interpreter is checked as its own exec)"
		return 0 ;;
	*)
		echo "fail $1 is neither an ELF nor a #! script (magic $_magic)"
		return 1 ;;
	esac
}


# guard_elf <path>: a FreeBSD-branded ELF only (the staged nvrm-info and libnvrm.so.1: a #! script is not one)
guard_elf()
{
	if [ ! -r "$1" ]; then echo "error $1 cannot be read"; return 2; fi
	[ "$(head -c 4 "$1" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || { echo "fail $1 is not an ELF file"; return 1; }
	guard_brand "$1"
}

# guard_trace <kdump text> <tool path> <report file>: every exec of the traced row.  kdump prints "pid comm EVENT ..."
# and comm may hold spaces, so the event is found by its name, not by a field number; a line of no known shape is an
# error.  The paths the kernel looked up between an execve call and its return (the image, a #! interpreter, the ELF
# interpreter) are the files that ran when the call returned success (JUSTRETURN or 0); after a failed execve (a
# PATH search miss) they are dropped.  Every file that ran must still exist at an absolute path and pass guard_brand:
# a relative or a vanished path is an error (it cannot be checked).  The tool itself must be among them (positive
# control).  Any kldload or kldunload call fails (kldunload names a file id, not a module, so any one fails).  The
# report file gets one line per file checked.
guard_trace()
{
	_dump=$1; _tool=$2; _rep=$3
	: > "$_rep"
	if [ ! -s "$_dump" ]; then echo "error the trace is empty: the row was not traced"; return 2; fi
	awk '
	function flush(p) { if (buf[p] == "") print "unresolved " p; else { n = split(buf[p], a, "\n"); for (i = 1; i <= n; i++) if (a[i] != "") print "exec " a[i] } delete buf[p] }
	{
		pid = $1
		if (!match($0, / (CALL|RET|NAMI) +/)) { print "unparsed " $0; next }
		ev = substr($0, RSTART + 1, RLENGTH - 1); sub(/ +$/, "", ev)
		arg = substr($0, RSTART + RLENGTH)
	}
	ev == "CALL" && arg ~ /^kldload\(/ { print "kldload " arg }
	ev == "CALL" && arg ~ /^kldunload/ { print "kldunload " arg }
	ev == "CALL" && arg ~ /^fexecve\(/ { print "unresolved " pid; inexec[pid] = 1; buf[pid] = ""; next }
	ev == "CALL" && arg ~ /^execve\(/ { inexec[pid] = 1; buf[pid] = ""; next }
	ev == "CALL" { if (inexec[pid]) { flush(pid); inexec[pid] = 0 } next }
	ev == "NAMI" && inexec[pid] { p = arg; sub(/^"/, "", p); sub(/"$/, "", p); buf[pid] = buf[pid] p "\n"; next }
	ev == "RET" && arg ~ /^f?execve / {
		if (arg ~ /^f?execve (JUSTRETURN|0)( |$)/) flush(pid); else delete buf[pid]
		inexec[pid] = 0
	}
	END { for (p in inexec) if (inexec[p]) flush(p) }
	' "$_dump" > "$_rep.raw"
	_rc=0; _err=0; _seen_tool=0; _n=0
	if grep -q '^unparsed ' "$_rep.raw"; then
		echo "error a trace line has no CALL, RET or NAMI: $(grep '^unparsed ' "$_rep.raw" | head -1 | cut -c10-90)" >> "$_rep"
		_err=1
	fi
	if grep -q '^unresolved ' "$_rep.raw"; then
		echo "error process $(grep '^unresolved ' "$_rep.raw" | head -1 | cut -c12-) ran an exec whose image has no path in the trace (fexecve of a descriptor, or lost NAMI records): it cannot be checked" >> "$_rep"
		_err=1
	fi
	if grep -qE '^(kldload|kldunload) ' "$_rep.raw"; then
		grep -E '^(kldload|kldunload) ' "$_rep.raw" | head -3 >> "$_rep"
		_rc=1
	fi
	while IFS= read -r _l; do
		case $_l in exec\ *) ;; *) continue ;; esac
		_p=${_l#exec }
		case $_p in
		/*) ;;
		*) echo "error a file ran by the relative path $_p: it cannot be checked" >> "$_rep"; _err=1; continue ;;
		esac
		if [ ! -e "$_p" ]; then echo "error $_p ran but no longer exists: it cannot be checked" >> "$_rep"; _err=1; continue; fi
		[ "$_p" != "$_tool" ] || _seen_tool=1
		_n=$((_n + 1))
		_r=$(guard_brand "$_p"); _s=$?
		echo "$_r" >> "$_rep"
		case $_s in 0) ;; 1) _rc=1 ;; *) _err=1 ;; esac
	done < "$_rep.raw"
	rm -f "$_rep.raw"
	if [ "$_rc" = 1 ]; then
		echo "fail the row ran a file that is not FreeBSD-native, or called kldload or kldunload: $(grep -E '^(fail|kldload|kldunload)' "$_rep" | head -3 | tr '\n' ';')"
		return 1
	fi
	if [ "$_err" = 1 ]; then echo "error the trace could not be checked completely: $(grep '^error' "$_rep" | head -1 | cut -c7-)"; return 2; fi
	if [ "$_seen_tool" != 1 ]; then echo "error the trace has no exec of $_tool (positive control): the row was not traced"; return 2; fi
	echo "pass $_n executed file(s), each FreeBSD-native; no kldload or kldunload"
	return 0
}

# guard_undef <module>: the undefined symbols of a .ko that belong to the Linuxulator or LinuxKPI (linux_, lkpi_,
# linuxkpi_).  pass with none, fail with the names, error when nm fails or lists no undefined symbol at all (every
# module needs some kernel symbol: an empty list means nm did not read it).
guard_undef()
{
	_nm=$(nm -u "$1" 2> /dev/null); _ns=$?
	if [ "$_ns" != 0 ]; then echo "error nm -u $1 exited $_ns: its symbols could not be read"; return 2; fi
	if [ -z "$_nm" ]; then echo "error nm -u $1 lists no undefined symbol: it could not be read"; return 2; fi
	_lx=$(printf '%s\n' "$_nm" | awk '$NF ~ /^(linux_|lkpi_|linuxkpi_)/ { print $NF }' | sort -u | tr '\n' ' ')
	if [ -n "$_lx" ]; then echo "fail $1 has undefined Linux or LinuxKPI symbols: ${_lx% }"; return 1; fi
	echo "pass $1 has no undefined Linux or LinuxKPI symbol"
	return 0
}

# guard_kld_eval <list before> <file>...: what the kld_list is after the files are sourced, in this order, the way rc
# sources them: a fresh sh with an empty environment, no input, an empty directory of its own, a time limit
# (GUARD_KLD_TIMEOUT seconds, 5 by default) and, when this runs as root, the user nobody.  Prints the list and returns 0;
# returns 1 and prints why when a fragment prints anything, ends with an error, leaves the shell early or is stopped.
# What this does and does not stop, exactly: PATH is /nonexistent, so a program named without a directory is not found
# (the shell's own commands only, status 127).  A program named by its absolute path (/usr/bin/touch ...) IS found and
# runs, and so does a redirection to an absolute path: nothing here stops it.  What limits it is the user: as root the
# evaluation runs as nobody, in a directory nobody cannot write (the scratch directory belongs to root, mode 755), so it
# can write only what every user can write (/tmp and /var/tmp), read what every user can read and use the network as
# nobody does.  Run unprivileged (the test's case, never a boot) it is the caller who runs it, with the caller's rights.
guard_kld_eval()
{
	_ge_before=$1; shift
	_ge_dir=$(mktemp -d /var/tmp/guard-kld.XXXXXXXX) || { echo "cannot make a scratch directory to read the kld files in"; return 1; }
	chmod 755 "$_ge_dir"
	_ge_who=
	[ "$(id -u)" != 0 ] || _ge_who="/usr/sbin/chroot -u nobody -g nobody /"
	: > "$_ge_dir/res"; : > "$_ge_dir/out"; chmod 666 "$_ge_dir/res" "$_ge_dir/out"
	mkdir "$_ge_dir/cwd"; chmod 755 "$_ge_dir/cwd"
	# the program the fresh shell runs: every fragment, then the list on descriptor 3
	_ge_prog='kld_list=$1; shift; for _f in "$@"; do . "$_f" || exit 70; done; printf "%s" "$kld_list" >&3'
	_ge_rc=0
	( cd "$_ge_dir/cwd" && /usr/bin/timeout "${GUARD_KLD_TIMEOUT:-5}" $_ge_who /usr/bin/env -i PATH=/nonexistent \
	    /bin/sh -c "$_ge_prog" kld-eval "$_ge_before" "$@" < /dev/null > "$_ge_dir/out" 2>&1 3> "$_ge_dir/res" ) || _ge_rc=$?
	if [ "$_ge_rc" = 124 ]; then rm -rf "$_ge_dir"; echo "does not end within ${GUARD_KLD_TIMEOUT:-5} seconds"; return 1; fi
	if [ "$_ge_rc" != 0 ]; then rm -rf "$_ge_dir"; echo "ends with an error (status $_ge_rc)"; return 1; fi
	if [ -s "$_ge_dir/out" ]; then _ge_o=$(head -c 200 "$_ge_dir/out" | tr '\n' ' '); rm -rf "$_ge_dir"; echo "prints something ($_ge_o)"; return 1; fi
	if [ ! -s "$_ge_dir/res" ] && [ -n "$_ge_before" ]; then rm -rf "$_ge_dir"; echo "leaves an empty list or leaves the shell before it ends"; return 1; fi
	cat "$_ge_dir/res"; rm -rf "$_ge_dir"
	return 0
}

# guard_kld_compare <list before> <list after> <file>: nothing of the list before is missing after (a module the kit
# strips on purpose may be), and nothing added is a module the kit refuses.  Prints "fail ..." and returns 1 if not.
guard_kld_compare()
{
	_gk_before=$1; _gk_after=$2
	for _gk_w in $_gk_before; do
		case " $_gk_after " in *" $_gk_w "*) continue ;; esac
		printf '%s\n' "${_gk_w##*/}" | grep -Eiq "$GUARD_FORBID_RE" && continue
		echo "fail $3 drops $_gk_w from the kit's list: the file replaces the list"
		return 1
	done
	_gk_bad=
	for _gk_w in $_gk_after; do
		case " $_gk_before " in *" $_gk_w "*) continue ;; esac
		_gk_b=${_gk_w##*/}; _gk_b=${_gk_b%.ko}
		printf '%s\n' "$_gk_b" | grep -Eiq "$GUARD_FORBID_RE" && _gk_bad="$_gk_bad$_gk_w "
	done
	[ -z "$_gk_bad" ] || { echo "fail $3 appends a module the kit refuses: $_gk_bad"; return 1; }
	return 0
}

# guard_kld_fragment <file> [list before]: an rc.conf.d/kld file of the base may stay when, sourced by a shell the way rc
# sources it (guard_kld_eval), it keeps every module of the list before it and adds only modules the kit does not refuse.
# The list before is two names the guard makes up, so a replacement or a clearing is seen whatever way the file does it
# (an assignment with a prefix, unset in any spelling, eval, a function), plus the list given as the second argument (the
# kit's own); a module the kit strips on purpose (GUARD_FORBID_RE) may be missing from it.  The file must print nothing and
# end without an error, in time.  Prints "pass ..." or "fail ..." and returns 0 or 1.  The lines are read first, cheaply,
# for the message that says what is wrong: unset, an assignment that does not begin with the kit's list, an expansion, a
# ; & or | after an assignment; they only refuse, they never pass a file.
guard_kld_fragment()
{
	_gk_file=$1; _gk_real=${2:-}
	_gk_unset='^[[:space:]]*unset([[:space:]].*)?kld_list'
	_gk_set='^[[:space:]]*(export[[:space:]]+)?kld_list='
	if grep -Eq "$_gk_unset" "$1"; then
		echo "fail $1 runs unset: it clears the list"
		return 1
	fi
	_gk_lines=$(sed -n -E "s/$_gk_set//p" "$1")
	# one assignment per line is judged on its own: an empty value (or one that is empty once the quotes are gone) is a
	# replacement by nothing, which a $(...) of the lines would swallow
	[ -z "$_gk_lines" ] && ! grep -Eq "$_gk_set" "$1" || while IFS= read -r _gk_line; do
		[ -n "$_gk_line" ] || { echo "fail $1 sets kld_list to nothing"; return 1; }
		_gk_plain=$(printf '%s' "$_gk_line" | tr -d "\"'")
		case $_gk_plain in
		*[\;\&\|]*) echo "fail $1 runs more than one command around kld_list (a ; & | or an unset): the guard cannot read it"; return 1 ;;
		'$kld_list '*|'$kld_list	'*|'${kld_list} '*|'${kld_list}	'*) ;;
		*) echo "fail $1 sets kld_list without appending to the kit's list"; return 1 ;;
		esac
	done <<GK_EOF
$_gk_lines
GK_EOF
	_gk_before="kit_module_a kit_module_b${_gk_real:+ $_gk_real}"
	if ! _gk_after=$(guard_kld_eval "$_gk_before" "$_gk_file"); then
		echo "fail $1 $_gk_after: the guard reads a kld file by running it, and it must print nothing and end well"
		return 1
	fi
	guard_kld_compare "$_gk_before" "$_gk_after" "$1" || return 1
	if [ "$_gk_after" = "$_gk_before" ]; then echo "pass $1 sets no kld_list"; else echo "pass $1 only appends modules the kit allows"; fi
	return 0
}

# guard_drop_kernel_lines <file>...: remove the kernel= selection of the base from loader files that exist and hold
# one, so the kit's kernel="kernel.test" is the only one (check-be.sh refuses two).  Prints the files it changed.
guard_drop_kernel_lines()
{
	for _gd in "$@"; do
		[ -f "$_gd" ] || continue
		grep -Eq '^[[:space:]]*kernel[[:space:]]*=' "$_gd" || continue
		sed -i '' -E '/^[[:space:]]*kernel[[:space:]]*=/d' "$_gd" || return 1
		echo "$_gd"
	done
	return 0
}

# guard_plain_path <path>: an absolute path of letters, numbers and / . _ - in plain form (no trailing /, //, . or ..
# component): the one-shot compares the physical path of the directory it makes with this text
guard_plain_path()
{
	case $1 in /*) ;; *) echo "fail $1 is not an absolute path"; return 1 ;; esac
	case $1 in *[!A-Za-z0-9/._-]*) echo "fail $1 may hold letters, numbers and / . _ - only"; return 1 ;; esac
	case $1 in */ | *//* | */./* | */../* | */. | */..) echo "fail $1 is not in plain form (no trailing /, //, . or .. component)"; return 1 ;; esac
	echo "pass $1 is a plain absolute path"
	return 0
}

# guard_copyout_dataset <copy-out path> <its dataset> <bootfs of every pool, one per word>: the copy-out must lie
# outside every boot environment root (the parent of a pool's bootfs, whatever its name: zroot/ROOT, zroot/bootenv,
# ...), or the run is written into the test boot environment and lost on the return.  A pool without bootfs ("-") has
# no boot environments.  No dataset, or no pool with a bootfs at all, is an error.
guard_copyout_dataset()
{
	_co=$1; _ds=$2; shift 2
	if [ -z "$_ds" ]; then echo "error copy-out $_co: no dataset found for it: it cannot be told whether it survives the return"; return 2; fi
	_roots=
	for _bf in "$@"; do
		case $_bf in '' | -) continue ;; */*) ;; *) echo "error copy-out $_co: bootfs '$_bf' is not a dataset below a pool"; return 2 ;; esac
		_br=${_bf%/*}
		_roots="$_roots $_br"
		case $_ds in
		"$_br" | "$_br"/*) echo "fail copy-out $_co is on $_ds, under the boot environment root $_br: the run would be lost on the return"; return 1 ;;
		esac
	done
	if [ -z "$_roots" ]; then echo "error copy-out $_co: no pool has a bootfs: the boot environment root cannot be told"; return 2; fi
	echo "pass copy-out $_co is on $_ds, outside the boot environment root(s)$_roots"
	return 0
}

# guard_stage_dir <dir> <needed paths>: a staged directory (the NVK build of make-be.sh -K, the uvm-bsd files of -u and
# -t).  The directory holds SHA256.txt, one line
# "SHA256 (relative/path) = <64 hex>" for every file; a path is relative and stays inside the directory; the list
# names every needed path; every file listed exists, equals its hash and is a FreeBSD-branded ELF (a .ko: an ELF, only when the caller says the stage holds a module).  On success it prints the listed paths, one per line, and returns 0; otherwise it
# prints "error <what is wrong>" and returns 1 (a list that is not readable, 2).
guard_stage_dir()
{
	_nd=$1; _nneed=$2; _nko=${3:-}; _ndata=${4:-}; _nl=$_nd/SHA256.txt
	[ -r "$_nl" ] || { echo "error no readable hash list $_nl"; return 2; }
	_np=$(awk '$1 == "SHA256" && NF == 4 && $3 == "=" { print $2 }' "$_nl" | sed -n 's/^(\(.*\))$/\1/p')
	_nlines=$(grep -c '^SHA256 (' "$_nl")
	[ -n "$_np" ] && [ "$(printf '%s\n' "$_np" | grep -c .)" = "$_nlines" ] \
	    || { echo "error $_nl has a line that is not SHA256 (path) = <64 hex>, or no line"; return 1; }
	# one path per line, read as it is: an unquoted "for _f in $_np" would split a name at a blank and expand a "*"
	# against the caller's working directory (the here-document keeps the loop in this shell, so return works)
	while IFS= read -r _f; do
		case $_f in /* | ../* | */../* | */.. | ..) echo "error $_nl lists $_f: a path must be relative and stay inside the build"; return 1 ;; esac
		_h=$(_gn=$_f awk '$1 == "SHA256" && $2 == "(" ENVIRON["_gn"] ")" && $3 == "=" && length($4) == 64 && $4 ~ /^[0-9a-f]+$/ { print $4 }' "$_nl")
		[ "$(printf '%s\n' "$_h" | grep -c .)" = 1 ] || { echo "error $_nl has no single full sha256 for $_f"; return 1; }
		[ -f "$_nd/$_f" ] || { echo "error missing $_nd/$_f"; return 1; }
		# a path that is only lexically inside the build can leave it through a symbolic link (a file, or a
		# directory of the path): the file read, hashed and installed must be the one inside the build
		_gr=$(realpath "$_nd/$_f" 2> /dev/null); _gb=$(realpath "$_nd" 2> /dev/null)
		case $_gr in "$_gb"/*) ;; *) echo "error $_nd/$_f resolves to ${_gr:-nothing}, outside the build"; return 1 ;; esac
		[ "$(sha256 -q "$_nd/$_f")" = "$_h" ] || { echo "error $_nd/$_f differs from the list"; return 1; }
		case $_f in
		*.ko) [ -n "$_nko" ] || { echo "error $_nd/$_f is a module: only a stage that expects one may list it"; return 1; }
			[ "$(head -c 4 "$_nd/$_f" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || { echo "error $_nd/$_f is not an ELF module"; return 1; } ;;
		*) case " $_ndata " in *" $_f "*) continue ;; esac	# a data file the caller names (a firmware image): hashed only
			_e=$(guard_elf "$_nd/$_f") || { echo "error ${_e#* }"; return 1; } ;;
		esac
	done <<EOF
$_np
EOF
	for _need in $_nneed; do
		printf '%s\n' "$_np" | grep -qx "$_need" || { echo "error $_nl does not list $_need"; return 1; }
	done
	printf '%s\n' "$_np"
	return 0
}

# guard_nvk_stage <dir>: the staged NVK build (make-be.sh -K); it lists the five NVK files
guard_nvk_stage()
{
	guard_stage_dir "$1" "lib/libvulkan_nvk_nvrm.so lib/libnvrm.so.1 bin/nvk-nvrm-compute bin/nvk-nvrm-probe bin/nvk-nvrm-draw"
}

# guard_uvm_stage <dir>: the staged uvm-bsd files (make-be.sh -u and -t): the module and the three test programs
guard_uvm_stage()
{
	guard_stage_dir "$1" "nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race" modules
}


# The manifest is data. Each referenced executable must also be in the
# kit's list of optional native files and pass its own ELF and hash checks.
guard_device_manifest()
{
	local directory allowed program
	directory=$1
	allowed=$2
	if ! awk -v allowed="$allowed" '
	    BEGIN {
	        count = split(allowed, names)
	        for (i = 1; i <= count; i++) valid[names[i]] = 1
	    }
	    NF != 2 && NF != 3 { exit 1 }
	    $1 !~ /^[a-z_0-9]+-[0-9]+$/ || seen[$1]++ { exit 1 }
	    $2 !~ /^device_[a-z0-9_]+$/ || !valid[$2] { exit 1 }
	    NF == 3 && $3 !~ /^[a-z0-9_]+$/ { exit 1 }
	    END { if (!NR) exit 1 }
	' "$directory/device-cuda-rows.txt"; then
		echo "fail invalid device coverage manifest"
		return 1
	fi
	for program in $(awk '!seen[$2]++ { print $2 }' "$directory/device-cuda-rows.txt"); do
		if [ ! -f "$directory/$program" ] || [ -L "$directory/$program" ]; then
			echo "fail missing or linked device probe $program"
			return 1
		fi
	done
	echo "pass device coverage manifest names staged native probes"
}

# guard_compiler_record DIR PIN: the staged nvptx-compile comes with compiler-build.tsv (device/compiler-record.sh: the line
# "openmesa<TAB>40 hex digits" and the line "SHA-256<TAB>nvptx-compile"), the hash is the binary's, and the commit is the one of the pin
# (compiler-pin.tsv: the line "openmesa<TAB>40 hex digits").  Prints "pass ... COMMIT" or "fail ...".
guard_compiler_record()
{
	local directory pin record commit want got pinned line
	directory=$1
	pin=$2
	record=$directory/compiler-build.tsv
	if [ ! -f "$record" ] || [ -L "$record" ]; then
		echo "fail nvptx-compile has no compiler-build.tsv: the commit of the compiler it was built from is not recorded"
		return 1
	fi
	commit=$(awk -F'\t' 'NR == 1 && $1 == "openmesa" && NF == 2 && $2 ~ /^[0-9a-f]{40}$/ { print $2 }' "$record")
	want=$(awk -F'\t' 'NR == 2 && NF == 2 && $1 ~ /^[0-9a-f]{64}$/ && $2 == "nvptx-compile" { print $1 }' "$record")
	if [ -z "$commit" ] || [ -z "$want" ] || [ "$(wc -l < "$record" | tr -d ' ')" != 2 ]; then
		echo "fail compiler-build.tsv does not hold the full openmesa commit and the hash of nvptx-compile"
		return 1
	fi
	got=$(sha256 -q "$directory/nvptx-compile" 2> /dev/null) || got=$(sha256sum "$directory/nvptx-compile" | cut -d' ' -f1)
	if [ "$got" != "$want" ]; then
		echo "fail nvptx-compile is not the binary that compiler-build.tsv records (its hash differs)"
		return 1
	fi
	pinned=
	[ -z "$pin" ] || pinned=$(awk -F'\t' 'NR == 1 && $1 == "openmesa" && NF == 2 && $2 ~ /^[0-9a-f]{40}$/ { print $2 }' "$pin" 2> /dev/null)
	if [ -z "$pinned" ]; then
		echo "fail there is no pin of the compiler to compare with (compiler-pin.tsv)"
		return 1
	fi
	if [ "$commit" != "$pinned" ]; then
		echo "fail the compiler was built from openmesa $commit, the pin is $pinned"
		return 1
	fi
	line=$(guard_compiler_answer "$directory/nvptx-compile") || { echo "$line"; return 1; }
	if [ "${line#pass }" != "$pinned clean git" ]; then
		echo "fail nvptx-compile says it was built from ${line#pass } (commit, changes, source); the pin is $pinned, built from a tree with no changes, from git"
		return 1
	fi
	echo "pass the compiler is the build of the commit of the pin, openmesa $commit"
}

# guard_compiler_answer BINARY: what the compiler says it was built from (nvptx-compile --version: the lines "commit: <40 hex digits | unknown>",
# "modified: <yes | no | unknown>" and "source: <git | option | unknown>"; the compiler of the pin gives "<commit> clean git").  Prints
# "pass COMMIT clean|modified|unknown SOURCE", or "fail ..." when the binary does not answer (a compiler older than the answer has no
# --version) or answers something else.  Asking the binary is the only way to know what it is: the files beside it say what someone wrote.
guard_compiler_answer()
{
	local out commit changes source
	out=$("$1" --version < /dev/null 2> /dev/null) || { echo "fail $1 does not answer --version: it is a compiler that does not say which source it was built from"; return 1; }
	[ "$(printf '%s\n' "$out" | sed -n 1p)" = nvptx-compile ] || { echo "fail the answer of $1 --version is not the one of nvptx-compile"; return 1; }
	commit=$(printf '%s\n' "$out" | awk '$1 == "commit:" && NF == 2 { print $2 }')
	changes=$(printf '%s\n' "$out" | awk '$1 == "modified:" && NF == 2 { print $2 }')
	source=$(printf '%s\n' "$out" | awk '$1 == "source:" && NF == 2 { print $2 }')
	case $commit in
	unknown) ;;
	*[!0-9a-f]* | "") echo "fail the commit in the answer of $1 --version is not 40 hexadecimal digits or unknown"; return 1 ;;
	*) [ ${#commit} -eq 40 ] || { echo "fail the commit in the answer of $1 --version is not 40 hexadecimal digits or unknown"; return 1; } ;;
	esac
	case $changes in
	no) changes=clean ;;
	yes) changes=modified ;;
	unknown) ;;
	*) echo "fail the answer of $1 --version has no 'modified:' line of yes, no or unknown"; return 1 ;;
	esac
	case $source in
	git | option | unknown) ;;
	*) echo "fail the answer of $1 --version has no 'source:' line of git, option or unknown"; return 1 ;;
	esac
	echo "pass $commit $changes $source"
}

# guard_device_staged_set DIR LIST: the names of the staged files that the record of the build must name: the device programs, the manifest and
# the libraries the programs link
guard_device_staged_set()
{
	(cd "$1" && { ls | grep -E '^(device_[a-z0-9_]+|device-cuda-rows[.]txt)$'; for _f in libcuda.so.1 libcudart.so.13 libcublas.so.13 libcublasLt.so.13 libnvrm.so.1 nvptx-compile; do [ -f "$_f" ] && echo "$_f"; done; true; } | sort | tr '\n' ' ')
}

# guard_device_same_set DIR: the record names exactly the files that are staged: none staged and not named (an extra file goes unseen otherwise),
# none named and not staged (a missing file is skipped otherwise); prints the difference and returns 1 when it is not so
guard_device_same_set()
{
	local staged named name extra="" absent=""
	staged=$(guard_device_staged_set "$1")
	named=$(awk -F'	' 'NR > 1 && $1 != "openmesa" { print $2 }' "$1/device-build.tsv" | sort | tr '\n' ' ')
	for name in $staged; do case " $named " in *" $name "*) ;; *) extra="$extra $name" ;; esac; done
	for name in $named; do case " $staged " in *" $name "*) ;; *) absent="$absent $name" ;; esac; done
	[ -z "$extra$absent" ] && return 0
	echo "${extra:+staged and not named in the record:$extra}${extra:+${absent:+; }}${absent:+named in the record and not staged:$absent}"
	return 1
}

# guard_device_build DIR [PIN]: the record of the build of the device programs (device-build.tsv, written by device/build-guard.sh from a
# tree with nothing uncommitted): the first line "commit<TAB>" and the full commit (40 hex digits), then "SHA256<TAB>NAME" lines, at least
# one for a device program, and every named file that is staged must have the recorded hash.  A run on a card is evidence only for
# programs this record ties to a commit.
guard_device_build()
{
	local directory pin record name want got line
	directory=$1
	pin=${2:-}
	record=$directory/device-build.tsv
	if [ ! -f "$record" ] || [ -L "$record" ]; then
		echo "fail missing or linked device-build.tsv"
		return 1
	fi
	if [ -f "$directory/nvptx-compile" ]; then
		line=$(guard_compiler_record "$directory" "$pin") || { echo "$line"; return 1; }
		if ! grep -q "^openmesa	${line##* }\$" "$record"; then
			echo "fail device-build.tsv does not name the openmesa commit of the staged compiler (${line##* })"
			return 1
		fi
	fi
	if [ -n "$(tail -c 1 "$record")" ]; then
		echo "fail device-build.tsv is cut off: its last line has no newline"
		return 1
	fi
	if ! awk -F'\t' '
	    NR == 1 { if ($1 != "commit" || NF != 2 || $2 !~ /^[0-9a-f]{40}$/) exit 1; next }
	    NR == 2 && $1 == "openmesa" { if (NF != 2 || $2 !~ /^[0-9a-f]{40}$/) exit 1; next }
	    NF != 2 || $1 !~ /^[0-9a-f]{64}$/ || $2 !~ /^[A-Za-z0-9_.-]+$/ || seen[$2]++ { exit 1 }
	    $2 ~ /^device_/ { programs++ }
	    END { if (NR < 2 || !programs) exit 1 }
	' "$record"; then
		echo "fail invalid device-build.tsv (the first line is the full commit, then a hash and a name for each program)"
		return 1
	fi
	while IFS="	" read -r want name || [ -n "$want" ]; do
		[ "$want" = commit ] && continue
		[ "$want" = openmesa ] && continue
		[ -f "$directory/$name" ] || continue
		got=$(sha256 -q "$directory/$name" 2> /dev/null) || got=$(sha256sum "$directory/$name" | cut -d' ' -f1)
		if [ "$got" != "$want" ]; then
			echo "fail $name is not the program the build recorded (hash differs from device-build.tsv)"
			return 1
		fi
	done < "$record"
	line=$(guard_device_same_set "$directory") || { echo "fail device-build.tsv and the staged files are not the same set ($line)"; return 1; }
	echo "pass device-build.tsv ties the staged device programs to commit $(sed -n 's/^commit	//p' "$record")"
}

# --- the MediaTek MT7925 rows --------------------------------------------------------
# Two optional rows that run after env-after, each only when make-be.sh set its switch: bt-mt7925 (-B, the
# ng_ubt module, native) and wifi-mt7925 (-w, mt76 on LinuxKPI, last of all).  Every value they share is named here once; make-be.sh, check-be.sh and the rc one-shot read
# these names.
GUARD_BT_LIST=SHA256.txt
GUARD_BT_FW_NAME=BT_RAM_CODE_MT7925_1_1_hdr.bin
GUARD_BT_MODULE=ng_ubt.ko
# how much of a usbconfig message the Bluetooth row quotes in its detail
GUARD_USB_ERR_BYTES=160
# TODO(MediaTek firmware loader, a future row): where that loader will read the firmware from.  bt-mt7925 does
# not install the image ( puts the card on ng_ubt's ignore list until the loader exists); confirm this one line then
GUARD_BT_FW_DIR=/boot/firmware/mediatek/mt7925
# the Bluetooth half of the card (usbconfig dump_device_desc), what a ubt attach looks like in dmesg, and the
# HCI_Reset (OGF 0x3, OCF 0x3) status 0x0c "Command Disallowed" line every boot without firmware showed since 2026-12-17
GUARD_BT_USB_VENDOR=0x13d3
GUARD_BT_USB_PRODUCT=0x3630
GUARD_BT_ATTACH_RE='^ubt[0-9]+: '
GUARD_BT_RESET_RE='OGF=0x3, OCF=0x3, status=0x0?c([^0-9a-f]|$)|Command Disallowed'
GUARD_WIFI_SUMS=SHA256SUMS
# the staged modules, in load order; the LinuxKPI 802.11 layer comes from the staged kernel.test and is loaded by name first
GUARD_WIFI_KOS="mt76_core.ko if_mt7925.ko"
GUARD_WIFI_LKPI=linuxkpi_wlan
# the firmware of pkg wifi-firmware-mt76-kmod-mt7925, already in the base boot environment
GUARD_WIFI_FW_DIR=/boot/firmware/mediatek/mt7925
GUARD_WIFI_FW_FILES="WIFI_MT7925_PATCH_MCU_1_1_hdr.bin WIFI_RAM_CODE_MT7925_1_1.bin"
GUARD_WIFI_IF=wlan0
# a kernel message that says a firmware image did not load
GUARD_FW_ERR_RE='firmware.*(fail|error|not found|cannot|unable|timeout)|(fail|error|unable|cannot).*firmware'

# guard_bt_stage <dir> <scratch dir>: the staged Bluetooth files (make-be.sh -B): SHA256.txt in the kit's format
# lists every file, a flat directory of at least one module and the firmware image; every hash equals; every module is
# an ELF with no Linux-layer dependency (kldxref), no undefined Linux symbol (nm) and linked by LLD.  Prints the listed
# names in list order (the modules load in that order) and returns 0; else "fail|error <why>" and 1 or 2.
guard_bt_stage()
{
	# every status is taken in the same list: make-be.sh runs under set -e, which would end this function silently
	_bss=0; _bs=$(guard_stage_dir "$1" "$GUARD_BT_FW_NAME" modules "$GUARD_BT_FW_NAME") || _bss=$?
	[ "$_bss" = 0 ] || { echo "$_bs"; return "$_bss"; }
	_bko=
	while IFS= read -r _bf; do
		case $_bf in
		*/*) echo "fail $1/$GUARD_BT_LIST lists $_bf: the stage is a flat directory"; return 1 ;;
		"$GUARD_BT_FW_NAME") ;;
		*.ko) _bko="$_bko $_bf" ;;
		*) echo "fail $1/$GUARD_BT_LIST lists $_bf: only modules and $GUARD_BT_FW_NAME belong in the Bluetooth stage"; return 1 ;;
		esac
	done <<GUARD_EOF
$_bs
GUARD_EOF
	[ -n "$_bko" ] || { echo "fail $1/$GUARD_BT_LIST lists no module: the ng_ubt module is missing"; return 1; }
	case " $_bko " in *" $GUARD_BT_MODULE "*) ;; *) echo "fail $1/$GUARD_BT_LIST lists no $GUARD_BT_MODULE (only:$_bko): the ng_ubt module is missing"; return 1 ;; esac
	for _bf in $_bko; do
		_bds=0; _bd=$(guard_kld_deps "$2" "$1/$_bf") || _bds=$?
		[ "$_bds" = 0 ] && [ -n "$_bd" ] || { echo "error kldxref could not read the dependencies of $_bf"; return 2; }
		for _bx in $_bd; do
			if guard_layer_name "$_bx"; then echo "fail $_bf depends on $_bx: not a FreeBSD-native module (the Bluetooth row loads no Linux layer)"; return 1; fi
		done
		_bu=$(guard_undef "$1/$_bf") || { echo "fail ${_bu#* }"; return 1; }
		_bu=$(guard_ko_linker "$1/$_bf") || { echo "fail ${_bu#* }"; return 1; }
	done
	printf '%s\n' "$_bs"
	return 0
}

# guard_kld_provides <kldxref -d -v output>...: "<name> <version>" for every interface the files export (MODULE_VERSION)
guard_kld_provides()
{
	awk '$1 == "interface" { n = $2; sub(/\.[0-9]+$/, "", n); v = $2; sub(/^.*\./, "", v); print n, v }' "$@"
}

# guard_kld_needs <kldxref -d -v output>: "<file> <name> <min> <max>" for every dependency a file declares (MODULE_DEPEND);
# the range is read as "(min,max)", which kldxref prints, and as "(min..max)"
guard_kld_needs()
{
	awk '/^\// { f = $1; sub(/^.*\//, "", f); next }
	$1 == "depends" && $2 == "on" { n = $3; sub(/\.[0-9]+$/, "", n); r = $4; gsub(/[()]/, "", r); sub(/\.\./, ",", r); split(r, m, ","); print f, n, m[1], m[2] }' "$1" | sort -u
}

# guard_wifi_stage <dir> <kernel dir> <scratch dir>: the staged mt76 Wi-Fi files (make-be.sh -w) against the kernel they
# must run on, without loading anything.  SHA256SUMS (sha256sum format: "<64 hex>  <name>") lists exactly mt76_core.ko and
# if_mt7925.ko; (1) each equals its line; (2) every dependency each module declares (MODULE_DEPEND, read by kldxref -d -v
# from the module's metadata: kernel, mt76_core, linuxkpi, linuxkpi_wlan) is exported by a file of the kernel directory,
# or of the stage (mt76_core); (3) the version that file exports (MODULE_VERSION) lies in the range the dependency
# declares.  These modules do not depend on the kernel configuration (a GB10TEST build is byte-identical to a GENERIC
# one), so what is checked is what the loader itself will resolve.  Prints the listed names; else "fail|error <why>".
guard_wifi_stage()
{
	_wd=$1; _wk=$2; _wsd=$3; _ws=$_wd/$GUARD_WIFI_SUMS
	[ -r "$_ws" ] || { echo "error no readable $GUARD_WIFI_SUMS in $_wd"; return 2; }
	awk 'NF != 2 || length($1) != 64 || $1 !~ /^[0-9a-f]+$/ || $2 !~ /^[A-Za-z0-9_.-]+$/ || seen[$2]++ { bad = 1 } END { exit bad || !NR }' "$_ws" \
	    || { echo "fail $_ws has a line that is not '<64 hex>  <name>', a name twice, or no line"; return 1; }
	_wn=$(awk '{ print $2 }' "$_ws")
	for _wf in $GUARD_WIFI_KOS; do
		printf '%s\n' "$_wn" | grep -qx "$_wf" || { echo "fail $_ws does not list $_wf"; return 1; }
	done
	for _wf in $_wn; do
		case " $GUARD_WIFI_KOS " in *" $_wf "*) ;; *) echo "fail $_ws lists $_wf: only $GUARD_WIFI_KOS belong in the Wi-Fi stage ($GUARD_WIFI_LKPI and the rest come from kernel.test)"; return 1 ;; esac
		[ -f "$_wd/$_wf" ] && [ ! -L "$_wd/$_wf" ] || { echo "fail $_wd/$_wf is missing or not a regular file"; return 1; }
		[ "$(sha256 -q "$_wd/$_wf" 2> /dev/null)" = "$(awk -v n="$_wf" '$2 == n { print $1 }' "$_ws")" ] || { echo "fail $_wd/$_wf differs from $GUARD_WIFI_SUMS"; return 1; }
		[ "$(head -c 4 "$_wd/$_wf" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || { echo "fail $_wd/$_wf is not an ELF module"; return 1; }
	done
	[ -d "$_wk" ] || { echo "error no kernel directory $_wk to resolve the dependencies in"; return 2; }
	rm -rf "$_wsd"; mkdir -p "$_wsd" || { echo "error cannot make $_wsd"; return 2; }
	for _wf in $GUARD_WIFI_KOS; do cp "$_wd/$_wf" "$_wsd/" || { echo "error cannot copy $_wf to $_wsd"; return 2; }; done
	# the statuses are taken in the same list: make-be.sh runs under set -e
	_wx1=0; kldxref -d -v "$_wsd" > "$_wsd.stage" 2> /dev/null || _wx1=$?
	_wx2=0; kldxref -d -v "$_wk" > "$_wsd.kernel" 2> /dev/null || _wx2=$?
	rm -rf "$_wsd"
	if [ "$_wx1" != 0 ] || [ "$_wx2" != 0 ] || ! grep -q '^[[:space:]]*interface kernel\.' "$_wsd.kernel"; then
		echo "error kldxref -d -v could not read the stage (exit $_wx1) or $_wk (exit $_wx2, it must export the kernel interface)"
		rm -f "$_wsd.stage" "$_wsd.kernel"; return 2
	fi
	_wneeds=$(guard_kld_needs "$_wsd.stage")
	_wprov=$(guard_kld_provides "$_wsd.kernel" "$_wsd.stage")
	rm -f "$_wsd.stage" "$_wsd.kernel"
	[ -n "$_wneeds" ] || { echo "error kldxref reports no dependency of $GUARD_WIFI_KOS: they could not be read"; return 2; }
	_wbad=$(printf '%s\n' "$_wneeds" | while read -r _f _n _lo _hi; do
		_vs=$(printf '%s\n' "$_wprov" | awk -v n="$_n" '$1 == n { print $2 }' | sort -un | tr '\n' ' ')
		if [ -z "$_vs" ]; then echo "$_f depends on $_n, which neither $_wk nor the stage exports;"; continue; fi
		_wok=0; for _v in $_vs; do [ "$_v" -ge "$_lo" ] && [ "$_v" -le "$_hi" ] && _wok=1; done
		[ "$_wok" = 1 ] || echo "$_f depends on $_n version $_lo to $_hi, and ${_vs% } is what is exported;"
	done)
	[ -z "$_wbad" ] || { echo "fail $(printf '%s' "$_wbad" | tr '\n' ' ') rebuild mt76_core.ko and if_mt7925.ko against kernel.test"; return 1; }
	printf '%s\n' "$_wn"
	return 0
}

# guard_boot_dmesg: the kernel messages of THIS boot.  The kernel's message buffer keeps the text of the boots before it, so a count
# or a judgment over all of it sees another boot's errors, and an offset taken at one time names other lines once the buffer has
# turned over; the buffer is read from its last "---<<BOOT>>---" line on (the whole buffer when it has no such line).
# Time: O(lines).  Space: O(lines).
guard_boot_dmesg()
{
	dmesg | awk '/^---<<BOOT>>---/ { n = NR } { l[NR] = $0 } END { for (i = n; i <= NR; i++) if (i > 0) print l[i] }'
}
