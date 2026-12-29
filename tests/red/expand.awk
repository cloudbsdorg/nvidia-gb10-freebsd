# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# expand.awk - the generators of a red table (see run.sh).
#   @each K=V K=V ...   items; the lines up to @end are repeated per item
#   {K} the key, {V} the value, {V1} {V2} {V3} its parts split at /
# Every other line is copied.  An @end without @each, an @each without @end
# and an item without = are errors (status 1, the line named on stderr).
function fail(msg) { print FILENAME ":" FNR ": " msg > "/dev/stderr"; bad = 1; exit 1 }
# every occurrence of tok in line replaced by text, as plain text: no
# character of text is special (gsub reads & and \ in a replacement)
function rep(line, tok, text,   out, at) {
	out = ""
	while ((at = index(line, tok)) > 0) {
		out = out substr(line, 1, at - 1) text
		line = substr(line, at + length(tok))
	}
	return out line
}
function emit(line, k, v,   parts, n, out, i) {
	out = rep(rep(line, "{K}", k), "{V}", v)
	n = split(v, parts, "/")
	for (i = 1; i <= 3; i++)
		out = rep(out, "{V" i "}", (i <= n ? parts[i] : ""))
	print out
}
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
