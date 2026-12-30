#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# qmd_fields_check.sh TABLE HEADERDIR - prove qmd_fields.tab against the
# public class headers it names.  HEADERDIR holds the files of the revision
# the table records, by name.  Per file: the SHA-256 is the one of the table,
# the first lines carry the MIT notice and no other licence.  Per layout: every
# field line has the name, bit range and stride the header gives, a "src"
# header is of the version the library writes, and an enumerated value is the
# header's own.  Exit 0 when all hold, 1 when one does not, 3 when the
# headers cannot be read (that is no proof either way).
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TABLE=${1:?table}
DIR=${2:?directory of the headers}
[ -s "$TABLE" ] || { echo "qmd_fields_check: the table $TABLE is missing or empty: no proof" >&2; exit 3; }
[ -s "$TABLE" ] || { echo "qmd_fields_check: the table $TABLE is missing or empty: no proof" >&2; exit 3; }
: "${TMPDIR:?TMPDIR names the scratch directory}"
fails=0
checks=0
W=$(mktemp -d "$TMPDIR/qmd-check.XXXXXX") || exit 3
trap 'rm -rf "$W"' EXIT INT TERM
bad() { fails=$((fails + 1)); echo "FAIL $*"; }
ok() { checks=$((checks + 1)); }
sum() { if command -v sha256 >/dev/null 2>&1; then sha256 -q "$1"; else sha256sum "$1" | awk '{ print $1 }'; fi; }

# The files: hash and notice.
awk '$1 == "sha256" { print $2, $3 }' "$TABLE" | while read -r f h; do
	[ -r "$DIR/$f" ] || { echo "FAIL $f: not in $DIR" >&2; exit 3; }
done || exit 3
awk '$1 == "sha256" { print $2, $3 }' "$TABLE" >"$W/files"
while read -r f h; do
	got=$(sum "$DIR/$f")
	if [ "$got" = "$h" ]; then ok; else bad "$f: sha256 $got, table $h"; fi
	if sed -n 1,25p "$DIR/$f" | grep -q 'Permission is hereby granted, free of charge' &&
	    ! sed -n 1,40p "$DIR/$f" | grep -qi 'GNU General Public\|GPL'; then
		ok
	else
		bad "$f: no MIT notice in the first lines, or a GPL notice"
	fi
done <"$W/files"

# The fields of one prefix of one header: NAME HI LO STRIDE, one per line.
fields() {	# fields FILE PREFIX
	awk -v p="$2" '
	function num(s,   t) {	# "1055", "(1055+(i)*64)" -> value at i = 0
		gsub(/[() ]/, "", s); sub(/\+i\*[0-9]+$/, "", s); return s + 0
	}
	function step(s,   t) {	# the multiplier of i, or 0
		gsub(/[() ]/, "", s)
		if (match(s, /\+i\*[0-9]+$/)) return substr(s, RSTART + 3) + 0
		return 0
	}
	$1 == "#define" && index($2, p "_") == 1 && $3 ~ /^MW\(/ {
		name = substr($2, length(p) + 2); sub(/\(i\)$/, "", name)
		body = $3; for (i = 4; i <= NF; i++) body = body $i
		sub(/^MW\(/, "", body); sub(/\)$/, "", body)
		n = index(body, ":"); hi = substr(body, 1, n - 1)
		if (substr(body, 1, 2) == "((") {	# ((a+(i)*s):(b+(i)*s))
			n = index(body, "):("); hi = substr(body, 1, n); lo = substr(body, n + 2)
		} else { lo = substr(body, n + 1) }
		print name, num(hi), num(lo), step(hi)
	}' "$1"
}
enums() {	# enums FILE PREFIX: NAME VALUE for the plain defines
	awk -v p="$2" '$1 == "#define" && index($2, p "_") == 1 && $3 ~ /^0x[0-9a-fA-F]+$/ {
		print substr($2, length(p) + 2), strtonum_($3) }
	function strtonum_(h,   i, v, c) { v = 0; h = tolower(substr(h, 3))
		for (i = 1; i <= length(h); i++) { c = index("0123456789abcdef", substr(h, i, 1)) - 1; v = v * 16 + c }
		return v }' "$1"
}

awk '$1 == "layout" { print $2, $3, $4 }' "$TABLE" >"$W/layouts"
while read -r id major minor; do
	awk -v id="$id" '($1 == "src" || $1 == "pos") && $2 == id { print $1, $3, $4 }' "$TABLE" >"$W/srcs"
	awk -v id="$id" '$1 == "f" && $2 == id { print $3, $4, $5, $6, $7 }' "$TABLE" >"$W/f"
	while read -r kind file prefix; do
		fields "$DIR/$file" "$prefix" >"$W/hdr"
		enums "$DIR/$file" "$prefix" >"$W/enum"
		[ -s "$W/hdr" ] || { bad "$id $file: no $prefix fields found"; continue; }
		if [ "$kind" = src ]; then
			want=$(printf 'QMDV%02d_%02d' "$major" "$minor")
			case $prefix in *_$want) ok ;; *) bad "$id $file: prefix $prefix is not $want, the version the library writes" ;; esac
		fi
		while read -r role name hi lo stride; do
			line=$(awk -v n="$name" '$1 == n { print $2, $3, $4 }' "$W/hdr")
			if [ -z "$line" ]; then bad "$id $file $role: $name is not in the header"; continue; fi
			set -- $line
			if [ "$1" = "$hi" ] && [ "$2" = "$lo" ] && [ "$3" = "$stride" ]; then ok
			else bad "$id $file $role $name: table $hi:$lo stride $stride, header $1:$2 stride $3"; fi
		done <"$W/f"
		# enumerated values
		awk -v id="$id" '$1 == "value" && $2 == id && $4 != "-" { print $3, $4, $5 }' "$TABLE" |
		while read -r role enum val; do
			name=$(awk -v r="$role" '$1 == r { print $2 }' "$W/f")
			got=$(awk -v n="${name}_$enum" '$1 == n { print $2 }' "$W/enum")
			if [ "$got" = "$val" ]; then echo ok >>"$W/okcount"
			else echo "FAIL $id $file $role ${name}_$enum: table $val, header ${got:-none}" >>"$W/vfail"; fi
		done
		[ -f "$W/okcount" ] && { checks=$((checks + $(wc -l <"$W/okcount"))); rm -f "$W/okcount"; }
		if [ -f "$W/vfail" ]; then
			cat "$W/vfail"
			fails=$((fails + $(wc -l <"$W/vfail")))
			rm -f "$W/vfail"
		fi
	done <"$W/srcs"
done <"$W/layouts"
echo "qmd_fields_check: $checks ok, $fails failed"
[ "$fails" -eq 0 ]
