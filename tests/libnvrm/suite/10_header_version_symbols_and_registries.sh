#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 10 of 13: header version symbols and registries
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- header version vs SOURCES, exported symbols --------------------------
want=$(awk '$1=="ogkm_tag"{print $2}' "$SRC/SOURCES")
grep -q "#define NVRM_RM_VERSION		\"$want\"" "$L/include/nvrm/nvrm.h"; rc=$?
expect_rc "NVRM_RM_VERSION equals SOURCES ogkm_tag ($want)" $rc 0
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T"{sub(/@.*/,"",$3); print $3}' | sort -u >"$W/exported.txt"
# declarations only: a comment line (one that starts with "/*" or " *") may
# name a manual page, nvrm_mem(3), which is not a function
grep -vE '^[[:space:]]*/?\*' "$L/include/nvrm/nvrm.h" "$L/include/nvrm/nvrm_info.h" "$L/include/nvrm/nvrm_device.h" "$L/include/nvrm/nvrm_mem.h" "$L/include/nvrm/nvrm_fields.h" "$L/include/nvrm/nvrm_chan.h" "$L/include/nvrm/nvrm_compute.h" "$L/include/nvrm/nvrm_monitor.h" "$L/include/nvrm/nvrm_sem.h" "$L/include/nvrm/nvrm_event.h" | grep -oE '\bnvrm_[a-z_0-9]+\(' | tr -d '(' | sort -u >"$W/declared.txt"
cmp -s "$W/exported.txt" "$W/declared.txt"; rc=$?
expect_rc "the library exports exactly the functions its public headers declare" $rc 0
[ $rc -eq 0 ] || diff "$W/exported.txt" "$W/declared.txt"
# symbol versions: discovery is NVRM_1.0, memory and VA NVRM_1.1, version
# numbers NVRM_1.2, channels NVRM_1.3, the version numbers that moved with
# the major NVRM_2.0, the compute and extended memory calls NVRM_2.1, the
# monitor NVRM_2.2, the semaphores and the OS event NVRM_2.3, and
# each version's calls are the ones its man page documents
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_1\.0$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported10.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_1\.1$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported11.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_1\.2$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported12.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_1\.3$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported13.txt"
grep '^nvrm_chan_' "$W/exported13.txt" >"$W/exported13c.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_2\.0$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported20.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_2\.1$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported21.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_2\.2$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported22.txt"
nm -D --defined-only "$O/lib/libnvrm.so.1" | awk '$2=="T" && $3 ~ /@@NVRM_2\.3$/ {sub(/@@.*/,"",$3); print $3}' | sort >"$W/exported23.txt"
grep '^nvrm_compute_' "$W/exported21.txt" >"$W/exported21p.txt"
grep '^nvrm_sem_' "$W/exported23.txt" >"$W/exported23s.txt"
grep '^nvrm_event_' "$W/exported23.txt" >"$W/exported23e.txt"
[ -s "$W/exported10.txt" ] && [ -s "$W/exported11.txt" ] && [ -s "$W/exported12.txt" ] && [ -s "$W/exported13.txt" ] && [ -s "$W/exported20.txt" ] && [ -s "$W/exported21.txt" ] && [ -s "$W/exported22.txt" ] && [ -s "$W/exported23.txt" ] && [ $(cat "$W/exported10.txt" "$W/exported11.txt" "$W/exported12.txt" "$W/exported13.txt" "$W/exported20.txt" "$W/exported21.txt" "$W/exported22.txt" "$W/exported23.txt" | wc -l) -eq $(wc -l <"$W/exported.txt") ]; rc=$?
expect_rc "every export is in NVRM_1.0, NVRM_1.1, NVRM_1.2, NVRM_1.3, NVRM_2.0, NVRM_2.1, NVRM_2.2 or NVRM_2.3, and all are used" $rc 0
readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_client_open@@NVRM_1\.1' && readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_enumerate@@NVRM_1\.0' && readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_chan_create@@NVRM_1\.3' && readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_monitor_query@@NVRM_2\.2' && readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_sem_pool_create@@NVRM_2\.3' && readelf --dyn-syms -W "$O/lib/libnvrm.so.1" | grep -q 'nvrm_event_open@@NVRM_2\.3'; rc=$?
expect_rc "readelf: discovery, memory, channel, monitor, semaphore and event symbol versions" $rc 0
# (LLD does not write the parent of a version node into the object, so the
# inheritance is checked where it is declared)
grep -q '^} NVRM_1\.0;$' "$L/Version.map" && grep -q '^} NVRM_1\.1;$' "$L/Version.map" && grep -q '^} NVRM_1\.2;$' "$L/Version.map" && grep -q '^} NVRM_1\.3;$' "$L/Version.map" && grep -q '^} NVRM_2\.0;$' "$L/Version.map" && grep -q '^} NVRM_2\.1;$' "$L/Version.map" && grep -q '^} NVRM_2\.2;$' "$L/Version.map"; rc=$?
expect_rc "Version.map: NVRM_1.1 inherits NVRM_1.0, NVRM_1.2 NVRM_1.1, NVRM_1.3 NVRM_1.2, NVRM_2.0 NVRM_1.3, NVRM_2.1 NVRM_2.0, NVRM_2.2 NVRM_2.1 and NVRM_2.3 NVRM_2.2" $rc 0
for v in NVRM_1.0 NVRM_1.1 NVRM_1.2 NVRM_1.3 NVRM_2.0 NVRM_2.1 NVRM_2.2 NVRM_2.3; do
	objdump -T "$O/lib/libnvrm.so.1" 2>/dev/null | grep -q "$v" || readelf -V "$O/lib/libnvrm.so.1" | grep -q "$v"
	rc=$?
	expect_rc "symbols carry the version $v" $rc 0
done
for f in nvrm_driver_version nvrm_rm_api_version nvrm_built_for_version; do
	readelf -Ws "$O/lib/libnvrm.so.1" | grep -Eq "$f@+NVRM_1[.]2([[:space:]]|$)"; rc=$?
	expect_rc "$f is exported at NVRM_1.2" $rc 0
done
# the calls that report the version of the interface moved to the new major
for f in nvrm_library_version nvrm_symbol_version nvrm_schema_version; do
	readelf -Ws "$O/lib/libnvrm.so.1" | grep -Eq "$f@+NVRM_2[.]0([[:space:]]|$)"; rc=$?
	expect_rc "$f is exported at NVRM_2.0" $rc 0
done

# ---- one family table --------------------------------------------------------
# The chip family names are published twice: by the driver (the architecture
# table of driver/core/archfloor/nv_arch_floor.h, whose names hw.nvidia and the
# preflight JSON carry) and by the library (the rows of the chip family table,
# whose names nvrm-info publishes).  They must be the same names: a consumer
# that compares the family of a GPU with the driver's name compares them as
# they are, with no table of its own.  A family the library publishes that the
# driver does not know is a failure here.
FLOORHDR=$SRC/driver/core/archfloor/nv_arch_floor.h
sed -n 's/^	ROW(0x[0-9a-f]*, "\([^"]*\)".*/\1/p' "$FLOORHDR" | sort -u > "$W/families-driver.txt"
sed -n 's/^[[:space:]]*\.name[[:space:]]*=[[:space:]]*"\([^"]*\)"[[:space:]]*,[[:space:]]*$/\1/p' $(ls "$L"/chips/*/*.c | grep -v /chips/shared/) | sort -u > "$W/families-libnvrm.txt"
_fam_missing=$(comm -13 "$W/families-driver.txt" "$W/families-libnvrm.txt")
if [ -z "$_fam_missing" ]; then
	ok "the chip families the library publishes are the families the driver publishes"
else
	bad "the chip families the library publishes that the driver does not know: $(printf '%s' "$_fam_missing" | tr '\n' ' ')"
fi
# the plant: a family the driver does not know is refused
M=$W/mut-family
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && sed -i '' '/^		\.name = "GA10x",$/{s/GA10x/GA11x/;}' "$M/libnvrm/chips/ga10x/ga10x.c"
sed -n 's/^[[:space:]]*\.name[[:space:]]*=[[:space:]]*"\([^"]*\)"[[:space:]]*,[[:space:]]*$/\1/p' $(ls "$M"/libnvrm/chips/*/*.c | grep -v /chips/shared/) | sort -u > "$W/families-plant.txt"
_fam_plant=$(comm -13 "$W/families-driver.txt" "$W/families-plant.txt")
if [ -n "$_fam_plant" ]; then
	ok "family plant: a family the driver does not know is refused"
else
	bad "family plant: a family the driver does not know was not refused"
fi

# ---- the chip and platform registries: one line per directory, no two sources of a name ----
# Every directory under chips/ (but chips/shared/) and under platform/ is named once in its
# registry file, every name there is such a directory, and each has its main source
# (chips/<name>/<name>.c, platform/<name>/nvrm_platform_<name>.c): a directory the registry
# does not name would be built or left out and never reached.  The sources of the library
# have distinct basenames (the mutants and the build name a file by it).
reg_dirs() {	# DIR SUBDIR: the directories of a library directory's SUBDIR, sorted (not shared)
	(cd "$1/$2" && for d in */; do [ "${d%/}" != shared ] && printf '%s\n' "${d%/}"; done) | sort
}
reg_names() {	# DIR SUBDIR MACRO: the names a registry file lists, sorted
	sed -n "s/^$3(\(.*\))\$/\1/p" "$1/$2/$4" | sort
}
reg_sources() {	# DIR SUBDIR: the directories that lack their main source
	for _n in $(reg_dirs "$1" "$2"); do
		case $2 in
		chips) [ -f "$1/chips/$_n/$_n.c" ] || printf '%s\n' "$_n" ;;
		platform) [ -f "$1/platform/$_n/nvrm_platform_$_n.c" ] || printf '%s\n' "$_n" ;;
		esac
	done
}
for _r in "chips NVRM_CHIP nvrm_chips.def" "platform NVRM_PLATFORM nvrm_platforms.def"; do
	_s=$(echo $_r | cut -d" " -f1); _m=$(echo $_r | cut -d" " -f2); _f=$(echo $_r | cut -d" " -f3)
	[ "$(reg_dirs "$L" "$_s")" = "$(reg_names "$L" "$_s" "$_m" "$_f")" ] && [ -z "$(reg_sources "$L" "$_s")" ]
	rc=$?
	expect_rc "every $_s directory is named once in $_f, every name is a directory, and each has its main source" $rc 0
	# the plants: an empty directory, one with a stale source, one the registry does not name
	for _plant in orphan-empty orphan-stale; do
		M=$W/mut-$_s-$_plant
		mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && mkdir "$M/libnvrm/$_s/orphan"
		[ "$_plant" = orphan-stale ] && : >"$M/libnvrm/$_s/orphan/old.c"
		[ "$(reg_dirs "$M/libnvrm" "$_s")" != "$(reg_names "$M/libnvrm" "$_s" "$_m" "$_f")" ]
		rc=$?
		expect_rc "$_s registry plant ($_plant): a directory the registry does not name is refused" $rc 0
	done
	M=$W/mut-$_s-nosource
	mkdir -p "$M" && cp -R "$L" "$M/libnvrm"
	_first=$(reg_names "$L" "$_s" "$_m" "$_f" | sed -n 1p)
	case $_s in
	chips) rm -f "$M/libnvrm/chips/$_first/$_first.c" ;;
	platform) rm -f "$M/libnvrm/platform/$_first/nvrm_platform_$_first.c" ;;
	esac
	[ -n "$(reg_sources "$M/libnvrm" "$_s")" ]
	rc=$?
	expect_rc "$_s registry plant (no source): a registered directory without its main source is refused" $rc 0
done
_dup=$(libfiles "$L" | sed 's|.*/||' | sort | uniq -d)
[ -z "$_dup" ]
rc=$?
expect_rc "no two sources of the library share a name ($_dup)" $rc 0

