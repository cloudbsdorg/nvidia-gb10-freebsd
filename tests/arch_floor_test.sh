#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
# User-space tests of the real architecture floor source
# against a fake kernel interface, in the default build, an amd64 build and
# an arm64 build of the GA100 firmware condition, plus mutants of the real
# source.
# Run: sh tests/arch_floor_test.sh

set -u
ulimit -c 0
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
WORK=${GB10_WORK:-$REPO/work}
mkdir -p "$WORK/tmp"
TESTROOT=$(mktemp -d "$WORK/tmp/arch-floor-test.XXXXXXXX") || exit 1
cleanup() { rm -rf "$TESTROOT"; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

SRCDIR=${ARCH_FLOOR_SRC:-$REPO/driver/core/archfloor}
FAKE=$TESTSDIR/arch_floor
TESTC=$FAKE/arch_floor_test.c
FWPATCH=$REPO/patches/freebsd/lifecycle/01-firmware-depend.diff
CC=${CC:-cc}
FAILED=0
KILLED=0

# build_variant SRCDIR MACHINE OUTPUT: compile the real source (strict
# warnings, as the kernel build treats them) and the test main, link, run.
# MACHINE is the machine architecture of the build under test; empty means
# the default of <machine/param.h>, which the fake machine/param.h gives.
# Returns 2 when a compile fails, else the test's own status.
build_variant() {
	_dir=$1
	_machine=$2
	_output=$3
	set -- -std=c11 -Wall -Werror -D_KERNEL
	if [ -n "$_machine" ]; then
		set -- "$@" "-DNV_ARCH_FLOOR_MACHINE=\"$_machine\""
	fi
	# amd64 has no VM_MEMATTR_DEVICE: that build must compile and map
	# without it.
	if [ "$_machine" = amd64 ]; then
		set -- "$@" -DFAKE_NO_MEMATTR_DEVICE
	fi
	set -- "$@" -I"$FAKE" -I"$_dir" -I"$REPO/driver/core/memattr"
	if ! "$CC" "$@" -c "$_dir/nv_arch_floor.c" -o "$_output.src.o"; then
		return 2
	fi
	if ! "$CC" "$@" -c "$TESTC" -o "$_output.test.o"; then
		return 2
	fi
	if ! "$CC" "$_output.src.o" "$_output.test.o" -o "$_output"; then
		return 2
	fi
	"$_output"
}

build_and_run() {
	build_variant "$1" "" "$2-default" || return $?
	build_variant "$1" amd64 "$2-amd64" || return $?
	build_variant "$1" aarch64 "$2-arm64" || return $?
}

printf '%s\n' '--- normal source ---'
if ! build_and_run "$SRCDIR" "$TESTROOT/pass"; then
	echo 'arch_floor_test.sh: FAIL (normal source)' >&2
	exit 1
fi

has_symbol() {
	nm "$1" | grep -q " [TtDdBbRr] $2\$"
}
for _sym in nv_arch_floor_probe nv_arch_floor_decide nv_arch_floor_format \
    nv_arch_floor_keyword nv_arch_floor_sysctl_init; do
	if has_symbol "$TESTROOT/pass-arm64.src.o" "$_sym"; then
		printf 'ok   defines %s\n' "$_sym"
	else
		printf 'FAIL the source does not define %s\n' "$_sym" >&2
		FAILED=$((FAILED + 1))
	fi
done

# Documentation facts the interface promises (man/nvidia.4 is the reference):
# the four sysctls, every verdict keyword and every message the source logs.
MAN=$REPO/man/nvidia.4
check_man() {
	if grep -q -F -e "$1" "$MAN"; then
		printf 'ok   nvidia(4): %s\n' "$2"
	else
		printf 'FAIL nvidia(4) does not say: %s\n' "$2" >&2
		FAILED=$((FAILED + 1))
	fi
}
for _v in hw.nvidia.min_architecture hw.nvidia.min_architecture_name \
    hw.nvidia.flagged_count hw.nvidia.flagged \
    hw.nvidia.refused_count hw.nvidia.refused; do
	check_man "$_v" "the sysctl $_v"
done
for _k in below-floor unknown no-firmware not-responding unreadable; do
	check_man ".Qq $_k" "the verdict keyword $_k"
done
# The manual's prose is not pinned here: the facts it must state are the
# names, which are derived from the source above and below.
# The switch is a loader tunable as well as a sysctl: the manual lists it
# in the section of the loader tunables.
if awk '/^\.Sh /{ insec = ($0 == ".Sh LOADER TUNABLES"); next } insec' "$MAN" |
    grep -q '^\.It Va hw\.nvidia\.enforce_floor'; then
	echo 'ok   nvidia(4) lists hw.nvidia.enforce_floor as a loader tunable'
else
	echo 'FAIL nvidia(4) does not list hw.nvidia.enforce_floor as a loader tunable' >&2
	FAILED=$((FAILED + 1))
fi

# The row tables are read by make preflight with awk: one row per line.  The
# third field is the chip key: the prefix of the chip and its two digits.
_declared=$(sed -n 's/^#define NV_ARCH_FLOOR_ARCH_COUNT[ 	]*\([0-9][0-9]*\).*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
_found=$(grep -c '^	ROW(0x[0-9a-f][0-9a-f]*, "[A-Za-z0-9]*", "[A-Z][A-Z][0-9][0-9]")' \
    "$SRCDIR/nv_arch_floor.h")
_fwdeclared=$(sed -n 's/^#define NV_ARCH_FLOOR_FIRMWARE_COUNT[ 	]*\([0-9][0-9]*\).*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
_rowmacro=$(grep -c '^	ROW(0x[0-9a-f]' "$SRCDIR/nv_arch_floor.h")
if [ -n "$_declared" ] && [ -n "$_fwdeclared" ] && [ "$_found" -eq "$_declared" ] &&
    [ "$_rowmacro" -eq $((_declared + _fwdeclared)) ]; then
	printf 'ok   all %s table rows are on one line (the declared count)\n' "$_declared"
else
	printf 'FAIL the table rows on one line (%s) do not match the declared count (%s)\n' "$_found" "$_declared" >&2
	FAILED=$((FAILED + 1))
fi
if [ "$(grep -c '^	ROW(0x17, 0x0, "GA100", "gsp_tu10x", "amd64")' \
    "$SRCDIR/nv_arch_floor.h")" -eq 1 ]; then
	echo 'ok   firmware row is on one line'
else
	echo 'FAIL firmware row is not on one line' >&2
	FAILED=$((FAILED + 1))
fi

# The docs name every family the code recognises below the floor: a family
# the table has and the manual does not name is a family a reader cannot
# look up.
_floorhex=$(sed -n 's/^#define NV_ARCH_FLOOR_MIN_ARCHITECTURE[ 	]*\(0x[0-9a-fA-F]*\).*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
_floordec=$(printf '%d' "$_floorhex")
_below=$(sed -n 's/^	ROW(\(0x[0-9a-fA-F]*\), "\([^"]*\)".*/\1 \2/p' \
    "$SRCDIR/nv_arch_floor.h" | while read -r _v _n; do
	if [ "$(printf '%d' "$_v")" -lt "$_floordec" ]; then
		printf '%s\n' "$_n"
	fi
done)
for _f in $_below; do
	if grep -q "$_f" "$MAN"; then
		printf 'ok   nvidia(4) names the family below the floor: %s\n' "$_f"
	else
		echo "FAIL nvidia(4) does not name the family below the floor: $_f" >&2
		FAILED=$((FAILED + 1))
	fi
	if grep -q "$_f" "$REPO/README.md"; then
		printf 'ok   the README names the family below the floor: %s\n' "$_f"
	else
		echo "FAIL the README does not name the family below the floor: $_f" >&2
		FAILED=$((FAILED + 1))
	fi
done

# the legend: every family the code knows is in the legend of the README and
# of nvidia(4), so that a family code a reader meets can be looked up
_all=$(sed -n 's/^	ROW(0x[0-9a-fA-F]*, "\([^"]*\)".*/\1/p' \
    "$SRCDIR/nv_arch_floor.h" | sort -u)
for _f in $_all; do
	if grep -q "$_f" "$MAN"; then
		printf 'ok   nvidia(4) names the family: %s\n' "$_f"
	else
		echo "FAIL nvidia(4) does not name the family: $_f" >&2
		FAILED=$((FAILED + 1))
	fi
	if grep -q "$_f" "$REPO/README.md"; then
		printf 'ok   the README names the family: %s\n' "$_f"
	else
		echo "FAIL the README does not name the family: $_f" >&2
		FAILED=$((FAILED + 1))
	fi
done

# The manual build prerequisites name the image the GA100 needs, read from
# the firmware row: the wording is the writer's, the names are the source's.
_image=$(sed -n 's/^	ROW(0x[0-9a-f]*, 0x[0-9a-f]*, "[^"]*", "\([^"]*\)", "[^"]*").*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
if [ -n "$_image" ] && grep -q "$_image" "$REPO/docs/MANUAL-BUILD.md" &&
    grep -q "$_image" "$REPO/PROVENANCE.md"; then
	printf 'ok   MANUAL-BUILD.md and PROVENANCE.md name the image %s\n' "$_image"
else
	echo 'FAIL MANUAL-BUILD.md or PROVENANCE.md does not name the GA100 image' >&2
	FAILED=$((FAILED + 1))
fi

# The provenance of the images: one chip, one image.  The chip of the
# firmware row is a GA10x chip, so the sentence that gives that chip its
# image must not give the family a second one.
_chip=$(sed -n 's/^	ROW(0x[0-9a-f]*, 0x[0-9a-f]*, "\([^"]*\)", "[^"]*", "[^"]*").*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
_prov=$(grep -F "$_image" "$REPO/PROVENANCE.md" | grep -F 'gsp_ga10x' | head -1)
_after=$(printf '%s' "$_prov" | sed 's/^[^;]*; //')
if [ -n "$_prov" ] && printf '%s' "$_prov" | grep -qF "$_chip uses the \`$_image\`" &&
    ! printf '%s' "$_after" | grep -q 'GA10x'; then
	printf 'ok   PROVENANCE.md gives %s one image, the %s\n' "$_chip" "$_image"
else
	echo "FAIL PROVENANCE.md does not give $_chip exactly one image" >&2
	FAILED=$((FAILED + 1))
fi

# The preflight help says which devices it covers.
if grep -q 'display-class' "$REPO/Makefile" &&
    grep -q 'other NVIDIA devices are not' "$REPO/Makefile"; then
	echo 'ok   the make help says which devices the preflight covers'
else
	echo 'FAIL the make help does not say which devices the preflight covers' >&2
	FAILED=$((FAILED + 1))
fi

# One set of refusal keywords.  The set is written three times: the C that
# logs the verdict, the shell that reads the kernel's answer and the JSON
# schema that names the states.  A keyword that is in one of them and not
# in the others makes the preflight emit a state its own schema refuses.
if python3 -I - "$REPO" <<'PYEOF'
import json, os, re, sys

repo = sys.argv[1]
c = open(os.path.join(repo, "driver/core/archfloor/nv_arch_floor.c")).read()
cset = set(re.findall(r"#define\s+NV_ARCH_FLOOR_KW_\w+\s+\"([^\"]+)\"", c))
assert cset, "the C source names no keyword"
assert "accept" in cset, cset
cset.discard("accept")
mk = open(os.path.join(repo, "scripts/make.sh")).read()
sets = []
for m in re.finditer(r"^[ \t]*([a-z-]+(?:\|[a-z-]+)+)\)[ \t]*$", mk, re.M):
    s = set(m.group(1).split("|"))
    if "below-floor" in s:
        sets.append(s)
assert len(sets) == 1, sets
sset = sets[0]
sch = json.load(open(os.path.join(repo, "schema/make-preflight-2.schema.json")))
enum = set(sch["properties"]["items"]["items"]["properties"]["support"]
           ["properties"]["state"]["enum"])
assert enum - {"supported"} == sset, (enum, sset)
assert sset == cset, (cset, sset)
PYEOF
then
	printf 'ok   the refusal keywords: the C, the shell and the schema name the same set\n'
else
	echo 'FAIL the refusal keywords differ between the C, the shell and the schema' >&2
	FAILED=$((FAILED + 1))
fi

# One set of chip families.  The table of record is the driver's header;
# the schema names the families twice (the architecture of a device and
# the name of the floor).  A family the schema does not name makes the
# preflight emit a document its own schema refuses.
if python3 -I - "$REPO" <<'PYEOF'
import json, os, re, sys

repo = sys.argv[1]
hdr = open(os.path.join(repo, "driver/core/archfloor/nv_arch_floor.h")).read()
fams = re.findall(r"^\tROW\(0x[0-9a-f]+, \"([^\"]+)\"", hdr, re.M)
assert fams, "the header names no family"
fams = set(fams)
sch = json.load(open(os.path.join(repo, "schema/make-preflight-2.schema.json")))
for path in (("properties", "items", "items", "properties", "support",
              "properties", "architecture"),
             ("properties", "min_architecture", "properties", "name")):
    node = sch
    for k in path:
        node = node[k]
    enum = set(node["enum"]) - {None}
    assert enum == fams, (path, sorted(enum), sorted(fams))
PYEOF
then
	printf 'ok   the chip families: the schema names the families of the header\n'
else
	echo 'FAIL the chip families of the schema differ from the table of the header' >&2
	FAILED=$((FAILED + 1))
fi

# The README describes the refused line the way the driver writes it: the
# parent device and the bound of the list are part of the format, and a
# script written from the README has to parse the same line.  The bound is
# the one in the header.
_max=$(sed -n 's/^#define NV_ARCH_FLOOR_MAX_FLAGGED[ 	]*\([0-9][0-9]*\).*/\1/p' \
    "$SRCDIR/nv_arch_floor.h")
_ref=$(grep -A 5 'hw.nvidia.flagged` has one line per' "$REPO/README.md" |
    head -6)
if [ -n "$_ref" ] && [ -n "$_max" ] && printf '%s' "$_ref" | grep -q 'parent' &&
    printf '%s' "$_ref" | grep -q "$_max"; then
	printf 'ok   the README describes the refused line: the parent and the bound\n'
else
	echo 'FAIL the README does not describe the refused line the way the driver writes it' >&2
	FAILED=$((FAILED + 1))
fi

# The switch that turns the floor from a report into a refusal: it is the
# difference between a card that attaches and a card that does not, so the
# manual page and the README name it.
check_man 'hw.nvidia.enforce_floor' 'the switch that enforces the floor'
# The wordings that say the opposite; the control lines prove the pattern sees
# each of them, in either word order.
STALE_FLOOR='attaches to nothing older|attaches to GA10x.*only|attaches only to GA10x|only attaches to GA10x'
for _line in 'it attaches to nothing older than GA10x' 'it attaches to GA10x and later only' \
    'nvidia.ko attaches only to GA10x and later' 'nvidia.ko only attaches to GA10x'; do
	if ! printf '%s\n' "$_line" | grep -iqE "$STALE_FLOOR"; then
		echo "FAIL the pattern of the stale below-floor wording does not see: $_line" >&2
		FAILED=$((FAILED + 1))
	fi
done
if grep -qF 'attach if it has the required firmware' "$REPO/README.md" &&
    grep -qF 'A recognized GPU below the floor can attach by default' "$REPO/man/nvidia.4" &&
    ! grep -iqE "$STALE_FLOOR" \
        "$REPO/README.md" "$REPO/man/nvidia.4" "$REPO/scripts/prepare-tree.sh" "$REPO/scripts/make.sh"; then
	printf 'ok   the build guides and manual describe the default below-floor attach\n'
else
	echo 'FAIL the build guides or manual misstate the default below-floor attach' >&2
	FAILED=$((FAILED + 1))
fi
if grep -q 'hw.nvidia.enforce_floor' "$REPO/README.md"; then
	printf 'ok   the README names the switch that enforces the floor\n'
else
	echo 'FAIL the README does not name the switch that enforces the floor' >&2
	FAILED=$((FAILED + 1))
fi

# The image's rule lives in the row: the machines whose build carries it.
# The MODULE_DEPEND that makes the image's firmware module a dependency of
# nvidia.ko carries the same condition, and the two must agree.
row_machines() {
	sed -n 's/^	ROW(0x17, 0x0, "GA100", "gsp_tu10x", "\([^"]*\)").*/\1/p' "$1"
}
patch_machines() {
	awk '/MODULE_DEPEND\(nvidia, nvidia_gsp_tu10x_fw_fw/ { print last; exit }
	     /#if/ { last = $0 }' "$1" |
	    sed -n 's/.*defined(__\([a-z0-9_]*\)__).*/\1/p'
}
check_fw_rule() {
	_r=$(row_machines "$1")
	_p=$(patch_machines "$2")
	[ "$_r" = amd64 ] && [ "$_p" = amd64 ]
}
if check_fw_rule "$SRCDIR/nv_arch_floor.h" "$FWPATCH"; then
	printf 'ok   the GA100 image: the row says amd64 and the patch guards it on amd64\n'
else
	echo "FAIL the GA100 image: the row says '$(row_machines "$SRCDIR/nv_arch_floor.h")' and the patch guards it on '$(patch_machines "$FWPATCH")'" >&2
	FAILED=$((FAILED + 1))
fi

# run_mutant NAME FILE SED-EXPRESSION: apply the expression to FILE (one of
# the two source files) in a private copy of the source directory.  A mutant
# must still compile and be killed by an assertion of the test.
run_mutant() {
	_name=$1
	_file=$2
	_expression=$3
	_dir=$TESTROOT/mutant-$_name
	_log=$TESTROOT/$_name.log

	mkdir -p "$_dir"
	cp "$SRCDIR/nv_arch_floor.c" "$SRCDIR/nv_arch_floor.h" "$_dir/"
	sed -e "$_expression" "$SRCDIR/$_file" > "$_dir/$_file"
	if cmp -s "$SRCDIR/$_file" "$_dir/$_file"; then
		echo "FAIL mutant $_name: substitution did not change $_file" >&2
		FAILED=$((FAILED + 1))
		return
	fi
	_rc=0
	build_and_run "$_dir" "$_dir/out" > "$_log" 2>&1 || _rc=$?
	if [ "$_rc" -eq 0 ]; then
		echo "FAIL mutant $_name survived" >&2
		FAILED=$((FAILED + 1))
		return
	fi
	if [ "$_rc" -eq 2 ] || ! grep -q '^FAIL ' "$_log"; then
		echo "FAIL mutant $_name did not fail by assertion" >&2
		sed -n '1,20p' "$_log" >&2
		FAILED=$((FAILED + 1))
		return
	fi
	KILLED=$((KILLED + 1))
	printf 'ok   mutant killed: %s\n' "$_name"
	sed -n '/^FAIL /p' "$_log" | sed -n '1,2p'
}

run_mutant floor-0x16 nv_arch_floor.h \
	's/^\(#define NV_ARCH_FLOOR_MIN_ARCHITECTURE[ 	]*\)0x17/\10x16/'
run_mutant floor-0x13 nv_arch_floor.h \
	's/^\(#define NV_ARCH_FLOOR_MIN_ARCHITECTURE[ 	]*\)0x17/\10x13/'
run_mutant floor-exclusive nv_arch_floor.c \
	's/architecture < NV_ARCH_FLOOR_MIN_ARCHITECTURE/architecture <= NV_ARCH_FLOOR_MIN_ARCHITECTURE/'
run_mutant row-ad10x-dropped nv_arch_floor.h '/^	ROW(0x19, /d'
run_mutant row-gb20x-dropped nv_arch_floor.h '/^	ROW(0x1b, /d'
run_mutant row-gb10x-dropped nv_arch_floor.h '/^	ROW(0x1a, /d'
run_mutant row-ga10x-dropped nv_arch_floor.h '/^	ROW(0x17, "GA10x"/d'
run_mutant firmware-row-dropped nv_arch_floor.h '/^	ROW(0x17, 0x0, "GA100"/d'
run_mutant vendor-guard-removed nv_arch_floor.c \
	's/if (pci_get_vendor(dev) != NV_ARCH_FLOOR_NVIDIA_VENDOR)/if (0)/'
run_mutant boot42-offset nv_arch_floor.h \
	's/^\(#define NV_ARCH_FLOOR_PMC_BOOT_42[ 	]*\)0xA00/\10x0/'
run_mutant arch-shift nv_arch_floor.h \
	's/^\(#define NV_ARCH_FLOOR_ARCH_SHIFT[ 	]*\)24/\120/'
run_mutant impl-shift nv_arch_floor.h \
	's/^\(#define NV_ARCH_FLOOR_IMPL_SHIFT[ 	]*\)20/\116/'
run_mutant resource-not-released nv_arch_floor.c \
	'/bus_release_resource(dev, SYS_RES_MEMORY, rid, res);/d'
run_mutant mapping-not-unmapped nv_arch_floor.c '/pmap_unmapdev(va, PAGE_SIZE);/d'
run_mutant map-length nv_arch_floor.c \
	's/nv_arch_floor_map(rman_get_start(res), PAGE_SIZE)/nv_arch_floor_map(rman_get_start(res), 2 * PAGE_SIZE)/'
run_mutant decode-not-restored nv_arch_floor.c \
	's/pci_disable_io(dev, SYS_RES_MEMORY);/(void)command;/'
run_mutant decode-not-enabled nv_arch_floor.c \
	's/pci_enable_io(dev, SYS_RES_MEMORY);/(void)command;/'
run_mutant dedupe-removed nv_arch_floor.c \
	's/if (strcmp(nv_arch_floor_flagged\[i\].location, location) == 0)/if (0)/'
run_mutant alloc-rf-active nv_arch_floor.c \
	's/SYS_RES_MEMORY, &rid, 0)/SYS_RES_MEMORY, \&rid, RF_ACTIVE)/'
run_mutant lock-removed nv_arch_floor.c '/mtx_lock(&nv_arch_floor_mtx);/d'
run_mutant overflow-not-counted nv_arch_floor.c \
	's/^		nv_arch_floor_flagged_count++;//'
run_mutant keyword-wrong nv_arch_floor.c \
	's/"below-floor"/"below_floor"/'
run_mutant keyword-bound-pointer nv_arch_floor.c \
	's|^#define NV_ARCH_FLOOR_KEYWORD_MAX.*$|#define NV_ARCH_FLOOR_KEYWORD_MAX (sizeof(nv_arch_floor_keywords[NV_ARCH_FLOOR_NOT_RESPONDING]))|'
run_mutant accept-count-not-down nv_arch_floor.c \
	's/if (nv_arch_floor_flagged_count > 0)/if (0)/'
run_mutant accept-entry-kept nv_arch_floor.c \
	's/^\t\tnv_arch_floor_nflagged--;$/\t\t;/'
run_mutant verdict-not-replaced nv_arch_floor.c \
	's/changed = 1;/changed = 0;/'
run_mutant location-not-decimal nv_arch_floor.c \
	's/"pci%u:%u:%u:%u"/"pci%02x:%02x:%02x.%x"/'
run_mutant log-not-against-parent nv_arch_floor.c \
	's/device_printf(pdev != NULL ? pdev : dev, "nvidia: %s\\n", line);/device_printf(dev, "%s\\n", line);/'

# The three failure cases are these: the read is not bounded by the
# size of the BAR, the mapping is not tested for NULL, and the mapping does
# not go through the memory-attribute policy of the project.
run_mutant bar-size-check-removed nv_arch_floor.c \
	's/if (rman_get_size(res) < NV_ARCH_FLOOR_PMC_BOOT_42_SIZE) {/if (0) {/'
run_mutant map-null-check-removed nv_arch_floor.c \
	's/if (va == NULL) {/if (0) {/'
run_mutant map-attribute-wrong nv_arch_floor.c \
	's/pmap_mapdev_attr(pa, size, VM_MEMATTR_DEVICE)/pmap_mapdev_attr(pa, size, VM_MEMATTR_WRITE_BACK)/'
run_mutant ram-policy-swapped nv_arch_floor.c \
	's/attr = nv_memattr_ram(NV_MEMATTR_CACHING_UNCACHED);/attr = nv_memattr_bar(NV_MEMATTR_CACHING_UNCACHED, 0);/'
run_mutant ram-page-predicate-wrong nv_arch_floor.c \
	's/if (vm_phys_paddr_to_vm_page(p) != NULL)/if (0)/'

# The floor is reported, not enforced: the switch that decides it.
run_mutant enforce-ignored nv_arch_floor.c \
	's/return (nv_arch_floor_enforce != 0);/return (1);/'
# Only the below-floor verdict is relaxed by the switch: a dead card, an
# unknown architecture, an unreadable card and a missing image still refuse.
run_mutant relax-every-verdict nv_arch_floor.c \
	's/if (verdict == NV_ARCH_FLOOR_BELOW_FLOOR)/if (verdict != NV_ARCH_FLOOR_ACCEPT)/'
run_mutant relax-not-responding nv_arch_floor.c \
	'/^nv_arch_floor_refuses(/,/^}/ s/^	return (1);$/	return (verdict != NV_ARCH_FLOOR_NOT_RESPONDING);/'
# A changed outcome is a new line: the probe after the switch changed.
run_mutant outcome-change-not-logged nv_arch_floor.c \
	's/entry->not_attached != refused) {/0) {/'
run_mutant outcome-not-stored nv_arch_floor.c \
	's/^	entry->not_attached = refused;$/	entry->not_attached = 0;/'
# The switch is a loader tunable, read before the first probe.
run_mutant tunable-removed nv_arch_floor.c '/^TUNABLE_INT(/d'
run_mutant tunable-wrong-name nv_arch_floor.c \
	's/TUNABLE_INT("hw.nvidia.enforce_floor"/TUNABLE_INT("hw.nvidia.enforce"/'
# The text says what the driver does and names the switch when it attaches.
run_mutant action-never-names-switch nv_arch_floor.c \
	's/^	if (refused)$/	if (1)/'
run_mutant action-text-swapped nv_arch_floor.c \
	's/"; not attaching"/"; attaching"/'

# A location past the published list keeps its verdict.
run_mutant locations-16-only nv_arch_floor.c \
	's/if (nv_arch_floor_nflagged < NV_ARCH_FLOOR_MAX_LOCATIONS) {/if (nv_arch_floor_nflagged < NV_ARCH_FLOOR_MAX_FLAGGED) {/'

# The rule that carries the image has a plant for each side: the machine
# list of the row, and the condition in the patch.
PLANT=$TESTROOT/plant-fw
mkdir -p "$PLANT"
sed -e 's/^	ROW(0x17, 0x0, "GA100", "gsp_tu10x", "amd64")/	ROW(0x17, 0x0, "GA100", "gsp_tu10x", "amd64 aarch64")/' \
    "$SRCDIR/nv_arch_floor.h" > "$PLANT/row.h"
sed -e 's/#if defined(__amd64__)/#if defined(__aarch64__)/' "$FWPATCH" > "$PLANT/patch.c"
if check_fw_rule "$PLANT/row.h" "$FWPATCH"; then
	echo 'FAIL plant row-machines survived' >&2
	FAILED=$((FAILED + 1))
else
	KILLED=$((KILLED + 1))
	printf 'ok   plant killed: row-machines\n'
fi
if check_fw_rule "$SRCDIR/nv_arch_floor.h" "$PLANT/patch.c"; then
	echo 'FAIL plant patch-condition survived' >&2
	FAILED=$((FAILED + 1))
else
	KILLED=$((KILLED + 1))
	printf 'ok   plant killed: patch-condition\n'
fi

if [ "$FAILED" -ne 0 ]; then
	echo "arch_floor_test.sh: FAIL ($FAILED failures)" >&2
	exit 1
fi
echo "arch_floor_test.sh: PASS ($KILLED mutants killed)"
