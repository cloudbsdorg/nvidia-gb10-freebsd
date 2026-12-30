# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# expand.awk - the generators of a red table (see run.sh).
#   @each K=V K=V ...   items; the lines up to @end are repeated per item
#   {K} the key, {V} the value, {V1} .. {V13} its parts split at /
# Every other line is copied.  An @end without @each, an @each without @end
# and an item without = are errors (status 1, the line named on stderr).
function fail(msg) { print FILENAME ":" FNR ": " msg > "/dev/stderr"; bad = 1; exit 1 }
# the line with {K}, {V}, {V1} {V2} {V3} replaced in one pass: what is
# inserted is never read again, and no character of it is special
function emit(line, k, v,   parts, n, out, at, tok, text, i, hit, name) {
	n = split(v, parts, "/")
	out = ""
	while ((at = index(line, "{")) > 0) {
		out = out substr(line, 1, at - 1)
		line = substr(line, at)
		hit = 0
		if (substr(line, 1, 3) == "{K}") { text = k; tok = 3; hit = 1 }
		else if (substr(line, 1, 3) == "{V}") { text = v; tok = 3; hit = 1 }
		else for (i = 1; i <= MAX_PARTS; i++) {
			name = "{V" i "}"
			if (substr(line, 1, length(name)) == name) {
				text = (i <= n ? parts[i] : ""); tok = length(name); hit = 1
			}
		}
		if (hit) { out = out text; line = substr(line, tok + 1) }
		else { out = out "{"; line = substr(line, 2) }
	}
	print out line
}
BEGIN { MAX_PARTS = 13 }
/^@each / {
	if (inside) fail("@each inside @each")
	inside = 1; nitems = 0; nbody = 0
	for (i = 2; i <= NF; i++) {
		if (index($i, "=") == 0) fail("item without =: " $i)
		nitems++
		key[nitems] = substr($i, 1, index($i, "=") - 1)
		val[nitems] = substr($i, index($i, "=") + 1)
	}
	next
}
/^@end/ {
	if (!inside) fail("@end without @each")
	for (j = 1; j <= nitems; j++)
		for (b = 1; b <= nbody; b++)
			emit(body[b], key[j], val[j])
	inside = 0
	next
}
inside { body[++nbody] = $0; next }
{ print }
END { if (inside && !bad) { print FILENAME ": @each without @end" > "/dev/stderr"; exit 1 } }
