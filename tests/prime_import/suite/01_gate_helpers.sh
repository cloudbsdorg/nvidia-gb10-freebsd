#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_test.sh, part 1 of 4: gate helpers
# Sourced by prime_import_test.sh; not a program of its own.
#

DMABUF=nvidia-drm/nvidia-drm-gem-dma-buf.c
DMABUFH=nvidia-drm/nvidia-drm-gem-dma-buf.h
LKPI=nvidia-drm/nvidia-drm-freebsd-lkpi.c
DRV=nvidia-drm/nvidia-drm-drv.c
SUBR=nvidia/nvidia_subr.c
OSF=nvidia/nv_pageimport_os.c
OSC=nvidia/nvidia_os.c
MKF=nvidia/Makefile
OSMEM=src/nvidia/arch/nvalloc/unix/src/osmemdesc.c
KAPIC=src/nvidia-modeset/kapi/src/nvkms-kapi.c

for f in "$PRISTINE/$DMABUF" "$PRISTINE/$DMABUFH" "$PRISTINE/$SUBR" "$PRISTINE/$OSC" "$PRISTINE/$MKF" \
    "$OGKMSRC/$OSMEM" "$OGKMSRC/$KAPIC"; do
	[ -f "$f" ] || { echo "FAIL: missing $f (run scripts/fetch-sources.sh)"; exit 1; }
done

# make_tree <dir> <patched>: copy the sources; apply the patches when asked.
make_tree() {
	_d=$1
	mkdir -p "$_d/nvidia-drm" "$_d/nvidia" "$_d/ogkm/$(dirname "$OSMEM")" "$_d/ogkm/$(dirname "$KAPIC")"
	for _f in $DMABUF $DMABUFH $LKPI $DRV $SUBR $OSC $MKF; do cp "$PRISTINE/$_f" "$_d/$_f" || return 1; done
	for _f in $OSMEM $KAPIC; do cp "$OGKMSRC/$_f" "$_d/ogkm/$_f" || return 1; done
	[ "$2" -eq 1 ] || return 0
	cp "$repo/driver/core/pageimport/nv_pageimport_os.c" "$_d/nvidia/nv_pageimport_os.c" || return 1
	. "$repo/tests/patch_lib.sh"
	_fb=$repo/patches/freebsd
	# the three diffs of the series that carry these files, in series order
	# (each applied to the files this tree holds)
	apply_sections "$_fb/display/03-drm-os-layer.diff" "$_d" $DMABUF $DMABUFH $LKPI $DRV ||
		{ echo "patches/freebsd/display/03-drm-os-layer.diff does not apply"; return 1; }
	apply_sections "$_fb/core/01-os-layer.diff" "$_d" $SUBR $OSC $MKF ||
		{ echo "patches/freebsd/core/01-os-layer.diff does not apply"; return 1; }
	apply_sections "$_fb/prime/01-page-import.diff" "$_d" $SUBR ||
		{ echo "patches/freebsd/prime/01-page-import.diff does not apply"; return 1; }
	_og=$repo/patches/ogkm
	apply_sections "$_og/memory/01-os-memdesc.diff" "$_d/ogkm" "$OSMEM" ||
		{ echo "patches/ogkm/memory/01-os-memdesc.diff does not apply"; return 1; }
	apply_sections "$_og/modeset/01-nvkms-kapi.diff" "$_d/ogkm" "$KAPIC" ||
		{ echo "patches/ogkm/modeset/01-nvkms-kapi.diff does not apply"; return 1; }
}

# check_tree <dir>: print the first defect found, nothing when there is none.
# the text of a C file as the preprocessor sees its lines: backslash-newline joined first, then comments removed
pp_lines() {
	awk '{ if (sub(/\\[ \t\r]*$/, "")) { acc = acc $0; next } print acc $0; acc = "" } END { if (acc != "") print acc }' "$1" > "$TMPD/pp-joined.c"
	strip_comments "$TMPD/pp-joined.c" "$TMPD/pp-nocomment.c"
	cat "$TMPD/pp-nocomment.c"
}

# The names of the three gate functions and their types: one file, read by the text scan below and by the AST check
GATE_NAMES=$repo/tests/data/gate_names.txt
# the trigraphs phase 1 would map: ??= is #, ??/ a backslash, and ??' ??( ??) ??! ??< ??> ??-
TRIGRAPH_RE="[?][?][=/'()!<>-]"

# gate_alt: the gate names of the names file as one regular expression alternation (a|b|c).  Every name must be
# an identifier (the same rule as tests/data/gate_ast_check.py), so a bar, a space, a carriage return or a leading
# digit in a name is an error (status 1), never a pattern of its own.
gate_alt() {
	_gan=$(grep -v -e '^#' -e '^[[:space:]]*$' "$GATE_NAMES" 2> /dev/null | cut -f1)
	[ -n "$_gan" ] || return 1
	if printf '%s\n' "$_gan" | grep -qvxE '[A-Za-z_][A-Za-z0-9_]*'; then return 1; fi
	printf '%s\n' "$_gan" | paste -s -d'|' -
}

# gate_pins: the pinned occurrences of the gate names (see check_tree), written to $TMPD
gate_pins() {
	cat > "$TMPD/gate-occ-lkpi.want" <<'GATE_OCC_END'
1 extern int nv_drm_pi_live_holds(void)
1 extern int nv_drm_pi_quiesce(int *held, int *kept)
1 extern void nv_drm_pi_keep(void)
1 if (nv_drm_pi_live_holds() > 0)
1 nv_drm_pi_keep()
1 case MOD_QUIESCE: if (nv_drm_pi_quiesce(&held, &kept) != 0)
1 case MOD_UNLOAD: if (nv_drm_pi_quiesce(&held, &kept) != 0)
GATE_OCC_END
	cat > "$TMPD/gate-occ-drv.want" <<'GATE_OCC_END'
1 if (nv_drm_pi_live_holds() > 0)
1 NV_DRM_LOG_ERR("" "" "" "" "", nv_drm_pi_live_holds())
1 nv_drm_pi_keep()
GATE_OCC_END
}

# gate_wanted lkpi|drv: the gate names that file uses, taken from its pinned occurrences (so the object check asks
# for an undefined reference to exactly the names the pin lists, whatever the names file holds)
gate_wanted() {
	gate_pins
	_gw=$(gate_alt) || return 1
	grep -oE "(^|[^A-Za-z0-9_])($_gw)([^A-Za-z0-9_]|$)" "$TMPD/gate-occ-$1.want" | grep -oE "$_gw" | sort -u | tr '\n' ' '
}

# gate_occ_bounded <names file> <source> <out>: gate_occurrences under another names file, killed after 20 seconds;
# status 1 when it had to be killed
gate_occ_bounded() {
	( GATE_NAMES=$1; gate_occurrences "$2" > "$3" ) &
	_bp=$!; _bi=0
	while kill -0 "$_bp" 2> /dev/null && [ "$_bi" -lt 20 ]; do sleep 1; _bi=$((_bi + 1)); done
	if kill -0 "$_bp" 2> /dev/null; then
		pkill -P "$_bp"; kill "$_bp" 2> /dev/null
		return 1
	fi
	wait "$_bp"
}

# gate_occurrences <file>: every statement (the text between two of ; { }) of the file, as the preprocessor sees it
# (spliced, comments gone, string literals emptied, white space folded), that holds a whole-token use of one of the
# gate names, with the number of uses in it.  Whole token: no identifier character on either side, so the guard's
# own nv_drm_pi_guard_handler is not one.  The list is compared with a pinned one: a new use, a lost use and a
# definition in any spelling all change it.
gate_occurrences() {
	_galt=$(gate_alt) || return 1
	pp_lines "$1" | tr '\n' ' ' | awk -v alt="$_galt" -v sq="'" '
	# empty the contents of every string and character literal, left to right, escapes honoured: a quote inside the
	# other kind of literal does not start one
	function blank(s,   out, p, q, re) {
		out = ""
		while (1) {
			p = match(s, "[\"" sq "]")
			if (p == 0) return out s
			q = substr(s, p, 1)
			out = out substr(s, 1, p)
			s = substr(s, p + 1)
			re = (q == "\"") ? "^([^\"\\\\]|\\\\.)*" : "^([^" sq "\\\\]|\\\\.)*"
			match(s, re)
			s = substr(s, RLENGTH + 1)
			out = out substr(s, 1, 1)
			s = substr(s, 2)
		}
	}
	BEGIN { re = "(^|[^A-Za-z0-9_])(" alt ")([^A-Za-z0-9_]|$)" }
	{
		$0 = blank($0)
		gsub(/[;{}]/, "\n"); n = split($0, seg, "\n")
		for (i = 1; i <= n; i++) {
			s = seg[i]; gsub(/[ \t]+/, " ", s); sub(/^ /, "", s); sub(/ $/, "", s)
			t = s; c = 0
			# the whole match is consumed and a space put back as the left boundary of the next one, so the loop
			# always shortens t (a one-character name ending the segment would otherwise match itself forever)
			while (match(t, re)) { c++; t = " " substr(t, RSTART + RLENGTH) }
			if (c > 0) print c " " s
		}
	}'
}

# trigraph_added <pristine> <new>: the lines <new> adds to <pristine> that hold a trigraph.  With -std=gnu17 they are
# ignored, but that rests on build variables (CSTD, -trigraphs) that no reviewed patch pins, so the text is
# refused.  Prints the first such line; returns 2, printing nothing, when the diff itself fails (the caller says so).
trigraph_added() {
	diff "$1" "$2" > "$TMPD/tri-diff.txt"; [ $? -le 1 ] || return 2
	grep '^>' "$TMPD/tri-diff.txt" | grep -E "$TRIGRAPH_RE" | head -1
	return 0
}

# gate_line_safe <compile line>: the line make prints for one object is run by the shell (it carries quoted -D
# values), so it must be plain words: no command separator, pipe, redirection, substitution or newline.
gate_line_safe() {
	case $1 in
	*';'*|*'|'*|*'&'*|*'<'*|*'>'*|*'`'*|*'$('*|*'
'*) return 1 ;;
	esac
	case $1 in 'cc '*) return 0 ;; esac
	return 1
}

# gate_arch_map <processor>: the FreeBSD MACHINE and MACHINE_ARCH of a processor name, printed as one line.
# The compile line must be the one of the architecture the host runs: bsd.kmod.mk adds -mno-outline-atomics when
# MACHINE_ARCH is aarch64, and an x86_64 clang refuses that flag ("does not support '-mno-outline-atomics'"), so
# asking make for the arm64 line on an amd64 host parses the source with flags that cannot be used there.  A
# processor this test does not know is refused (status 1, nothing printed): the caller then does not run, rather
# than run with the flags of another architecture.
gate_arch_map() {
	case ${1:-} in
	amd64|x86_64) echo "amd64 amd64" ;;
	aarch64|arm64) echo "arm64 aarch64" ;;
	*) return 1 ;;
	esac
}

# gate_arch: the same for the running host: uname -p names the processor (on FreeBSD: amd64 or aarch64), and a
# host whose uname -p says nothing useful is asked again with uname -m.  Status 1 when the architecture is not
# one this test knows: the check refuses to run on it, it does not fall back to another architecture's flags.
gate_arch() {
	_gp=$(uname -p 2> /dev/null) || _gp=
	_gm=$(gate_arch_map "$_gp") && { echo "$_gm"; return 0; }
	_gp=$(uname -m 2> /dev/null) || _gp=
	_gm=$(gate_arch_map "$_gp") || return 1
	echo "$_gm"
}

# gate_ast <tree> <file>: the AST of one patched nvidia-drm source (lkpi.c or drv.c), parsed by clang with the
# module's own compile line, so that macros, token pasting, typedefs and attributes are resolved before the
# names are looked at.  The flags are the ones make prints for that object in a prepared build tree
# (PRIME_BUILD_TREE, default $WORK/build/tree) FOR THE ARCHITECTURE THIS HOST RUNS: make is asked with this
# host's MACHINE and MACHINE_ARCH, never with a hard-coded pair, because the flags of one architecture are not
# the flags of another (bsd.kmod.mk adds -mno-outline-atomics for aarch64 and an x86_64 clang refuses it).  The
# tree's generated headers and the kernel and drm-kmod trees it was configured against (its .gb10-sysdir stamp)
# are what the source includes.  The patched file replaces the
# one of the tree; the headers of the tree under test come first (a quoted include looks next to the file).
# tests/data/gate_ast_check.py then refuses every declaration named exactly one of the gate names that is not
# the external declaration.  Prints the first defect, or AST-OK as its only line when there is none: the caller
# demands that word, so a run that died before it (a failed expansion, an unset variable) is a defect and never
# reads as clean.  This never skips: no clang, no prepared tree, a source that does not parse is a defect.
gate_ast() {
	_gt=$1; _gb=$2
	command -v clang > /dev/null 2>&1 || { echo "D6: clang is not installed: the AST check of the gate names cannot run, and it does not skip"; return; }
	_gd=${PRIME_BUILD_TREE:-$WORK/build/tree}/nvidia-drm
	_gs=$_gd/.gb10-sysdir
	[ -f "$_gs" ] && [ -f "$_gd/Makefile" ] || { echo "D6: no prepared nvidia-drm build tree at $_gd (set PRIME_BUILD_TREE): the AST check of the gate names needs the compile line and the generated headers"; return; }
	_gsys=$(awk '$1 == "sysdir" { print $2 }' "$_gs"); _gtop=$(awk '$1 == "bsdsrctop" { print $2 }' "$_gs"); _gdrm=$(awk '$1 == "drmkmoddir" { print $2 }' "$_gs")
	[ -n "$_gsys" ] && [ -n "$_gtop" ] && [ -n "$_gdrm" ] || { echo "D6: $_gs does not name sysdir, bsdsrctop and drmkmoddir"; return; }
	_gname=${_gb%.c}
	# the compile line is asked for THIS architecture: the flags make prints depend on MACHINE and MACHINE_ARCH
	# (bsd.kmod.mk adds -mno-outline-atomics when MACHINE_ARCH is aarch64, and an x86_64 clang refuses that flag),
	# so they are asked for the running host and not for a hard-coded pair.  An architecture this test does not
	# know is refused here: the check does not run with the flags of another architecture.
	_garch=$(gate_arch) || { echo "D6: the architecture of this host ($(uname -m 2> /dev/null)) is not one this check knows (amd64 or aarch64): the module's compile line cannot be asked for"; return; }
	_gmachine=${_garch%% *}
	_gmachine_arch=${_garch#* }
	( cd "$_gd" && env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOBJDIR -u MAKEOBJDIRPREFIX make -n -B \
	    MACHINE="$_gmachine" MACHINE_ARCH="$_gmachine_arch" SYSDIR="$_gsys" BSDSRCTOP="$_gtop" DRMKMODDIR="$_gdrm" "$_gname.o" ) 2> "$TMPD/ast-make.err" | grep '^cc ' > "$TMPD/ast-cc.txt"
	[ -s "$TMPD/ast-cc.txt" ] || { echo "D6: make prints no compile line for $_gname.o in $_gd: $(head -1 "$TMPD/ast-make.err")"; return; }
	[ "$(wc -l < "$TMPD/ast-cc.txt" | tr -d ' ')" = 1 ] || { echo "D6: make prints more than one compile line for $_gname.o"; return; }
	_gline=$(cat "$TMPD/ast-cc.txt")
	gate_line_safe "$_gline" || { echo "D6: the compile line of $_gname.o is not plain words (a separator, pipe, redirection or substitution): it is not run"; return; }
	# the flags are the ones of this architecture: on amd64 the aarch64-only flag must not be in the line (an
	# x86_64 clang refuses it, with -Werror that is an error); on aarch64 it may be there, and is when make
	# prints it.  The same line gives the flags to the syntax-only run below and to the object compile further
	# down: one architecture, one set of flags.
	case $_gmachine_arch in
	amd64) case $_gline in
		*-mno-outline-atomics*) echo "D6: the compile line of $_gname.o carries -mno-outline-atomics, which is an aarch64-only flag: an amd64 clang refuses it, so the source cannot be parsed with it"; return ;;
		esac ;;
	esac
	# the line is shell syntax (it carries quoted -D values): split it by the shell, then drop what makes an object
	eval "set -- $_gline"
	shift
	_gn=$#; _gskip=0
	for _ga in "$@"; do
		if [ "$_gskip" = 1 ]; then _gskip=0; continue; fi
		case $_ga in
		-MD|-c|-MF*|-MT*|*.c) ;;
		-o) _gskip=1 ;;
		*) set -- "$@" "$_ga" ;;
		esac
	done
	shift "$_gn"
	( cd "$_gd" && clang -I"$_gt/nvidia-drm" "$@" -fsyntax-only -Xclang -ast-dump=json -Xclang -ast-dump-filter=nv_drm_pi_ "$_gt/nvidia-drm/$_gb" ) > "$TMPD/ast-$_gname.json" 2> "$TMPD/ast-$_gname.err"
	_grc=$?
	[ "$_grc" -eq 0 ] || { echo "D6: clang does not parse $_gb with the module's flags (rc=$_grc): $(grep -m1 'error' "$TMPD/ast-$_gname.err")"; return; }
	python3 -I -B "$repo/tests/data/gate_ast_check.py" "$GATE_NAMES" < "$TMPD/ast-$_gname.json" > "$TMPD/ast-$_gname.out" 2>&1 || { echo "D6: the AST check of $_gb did not run: $(head -1 "$TMPD/ast-$_gname.out")"; return; }
	[ ! -s "$TMPD/ast-$_gname.out" ] || { echo "D6: $_gb: $(head -1 "$TMPD/ast-$_gname.out")"; return; }
	# the symbols: the AST cannot see an assembler name (an __asm__ alias or label, which names the stub's symbol by
	# a string).  In the object of the same source (same flags) every gate name the file calls must be an UNDEFINED
	# symbol, and no gate name may be defined: a call bound to a stub shows as a missing undefined reference, a stub
	# under the gate's own symbol as a defined one.  The names the files call are the pinned occurrences.
	( cd "$_gd" && clang -I"$_gt/nvidia-drm" "$@" -c -o "$TMPD/gate-$_gname.o" "$_gt/nvidia-drm/$_gb" ) 2> "$TMPD/gate-$_gname-o.err"
	_grc=$?
	[ "$_grc" -eq 0 ] || { echo "D6: clang does not compile $_gb with the module's flags (rc=$_grc): $(grep -m1 'error' "$TMPD/gate-$_gname-o.err")"; return; }
	case $_gb in
	nvidia-drm-freebsd-lkpi.c) _gk=lkpi ;;
	nvidia-drm-drv.c) _gk=drv ;;
	*) echo "D6: no pinned occurrences for $_gb"; return ;;
	esac
	_gwant=$(gate_wanted "$_gk")
	[ -n "$_gwant" ] || { echo "D6: no gate names in the pinned occurrences of $_gb"; return; }
	nm "$TMPD/gate-$_gname.o" > "$TMPD/gate-$_gname.nm" 2> "$TMPD/gate-$_gname-nm.err" || { echo "D6: nm cannot read the object of $_gb: $(head -1 "$TMPD/gate-$_gname-nm.err")"; return; }
	_galt=$(gate_alt) || { echo "D6: the gate names cannot be read from $GATE_NAMES"; return; }
	awk -v alt="$_galt" -v want="$_gwant" '
		$NF ~ ("^(" alt ")$") { if ($(NF - 1) == "U") seen[$NF] = 1; else print $NF " is defined in the object (symbol type " $(NF - 1) ")" }
		END { n = split(want, w, " "); for (i = 1; i <= n; i++) if (!seen[w[i]]) print "the object has no undefined reference to " w[i] ", which the source calls (the calls are bound to something else)" }
	' "$TMPD/gate-$_gname.nm" > "$TMPD/gate-$_gname.sym"
	[ ! -s "$TMPD/gate-$_gname.sym" ] || { echo "D6: $_gb: $(head -1 "$TMPD/gate-$_gname.sym")"; return; }
	echo AST-OK
}

# gate_ast_both <tree>: gate_ast over lkpi.c and drv.c; prints the first defect, or AST-OK when both are clean
gate_ast_both() {
	for _f in nvidia-drm-freebsd-lkpi.c nvidia-drm-drv.c; do
		_ast=$(gate_ast "$1" "$_f")
		[ "$_ast" = AST-OK ] || { echo "${_ast:-D6: the AST check of $_f printed nothing}"; return; }
	done
	echo AST-OK
}

