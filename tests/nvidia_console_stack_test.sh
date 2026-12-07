#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# nvidia_console_stack_test.sh - no NVKMS KAPI structure larger than
# NVC_MAX_STACK_KAPI_BYTES lives in a kernel stack frame of the
# nvidia_console module, and every structure that does live on the stack
# is guarded by a compile-time assertion that fails the build when the
# driver grows it.
#
#   (a) the limit is a named constant with a number;
#   (b) every KAPI structure the module declares by value in a function
#       body is on the guard header's list of stack structures, and every
#       structure on that list is one the module really declares.  Every
#       declaration form counts: one name, several names, an array of any
#       depth, an initializer, a qualified or a split declaration;
#   (c) a module structure that holds a KAPI structure by value is never
#       declared by value in a function body either, so the structure
#       cannot be smuggled onto the stack inside a wrapper;
#   (d) with the prepared NVIDIA tree, each of them really is at or below
#       the limit, measured from the driver's own header;
#   (e) the guard bites: a scratch copy of the guard header with the limit
#       at one byte does not compile, and the diagnostic names the limit
#       and says what to do;
#   (f) every heap allocation is accounted for on every way out of the
#       function that made it: freed, or handed to the caller through an
#       output parameter or a returned pointer.  A free that is the body
#       of a conditional statement does not account for the paths that
#       do not take it;
#   (g) a refused provider leaves no half-filled function table behind;
#   (h) the controls: the old stack request, a wrapper on the stack, a
#       dropped free, a leaking void function, a conditional free and a
#       provider without its cleanup are all caught.
#
# Environment:
#   GB10_WORK  work root holding build/tree; defaults to <repo>/work. The
#              size measurement (d) and the guard compile (e) need it; the
#              rest of the suite runs without it, and the suite then skips
#              (exit 77) rather than passing silently.
#
# Run: sh tests/nvidia_console_stack_test.sh   (TMPDIR defaults to <repo>/tmp)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH='' cd -- "$HERE/.." && pwd -P)
TMPDIR=${TMPDIR:-$REPO/tmp}
mkdir -p "$TMPDIR" || exit 99
export TMPDIR
W=$(mktemp -d "$TMPDIR/nvidia-console-stack-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAIL=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }

SRC="$REPO/src/nvidia-console"
GUARD="$SRC/nvidia_console_kapi_guard.h"
ROOT=${GB10_WORK:-$REPO/work}
KAPIINC="$ROOT/build/tree/common/inc"
LIMIT_NAME=NVC_MAX_STACK_KAPI_BYTES
SKIP="skip: the size and guard checks need a prepared NVIDIA tree; set GB10_WORK to a work root holding build/tree/common/inc/nvkms-kapi.h"

# --- the reader of the sources ---------------------------------------------
# locals.awk prints:
#   KAPI <type> <count> <file> <line>  a KAPI structure declared by value
#                                       in a function body, <count> objects
#   WRAP <type> <file> <line>          a module structure that holds a KAPI
#                                       structure by value
#   USE  <type> <count> <file> <line>  such a module structure declared by
#                                       value in a function body
#
# A declaration inside a struct or union body is a member, not a local, so
# the brace context is tracked: a body opened by a struct or union
# definition is not a function body.
#
# -v wrappers="A B" names the module structures that hold a KAPI structure;
# the second pass uses it.
cat > "$W/locals.awk" <<'AWKEOF'
BEGIN {
	nwrap = split(wrappers, wlist, " ")
	for (i = 1; i <= nwrap; i++)
		if (wlist[i] != "")
			wset[wlist[i]] = 1
}

# The declarators of one declaration: "a", "b[4]", "c[2][3]", "d = { 0 }".
# The count is the number of objects the declaration puts on the stack.
function parse_decl(text, file, line,   kind, type, rest, n, i, parts, decl, name, count, dims, unknown) {
	sub(/;.*$/, "", text)
	sub(/^[ \t]+/, "", text)
	sub(/^[ \t]*(static|extern|const|volatile|register|auto)[ \t]+/, "", text)
	if (!match(text, /^(struct|union)[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]+/))
		return
	type = substr(text, RSTART, RLENGTH)
	sub(/^(struct|union)[ \t]+/, "", type)
	sub(/[ \t]+$/, "", type)
	rest = substr(text, RSTART + RLENGTH)
	if (depth == 0)
		return
	if (type ~ /^NvKmsKapi/) {
		if (ctx[depth] == "s")
			kind = "WRAP"
		else
			kind = "KAPI"
	} else if ((ctx[depth] != "s") && (type in wset))
		kind = "USE"
	else
		return
	n = split(rest, parts, ",")
	for (i = 1; i <= n; i++) {
		decl = parts[i]
		sub(/^[ \t]+/, "", decl)
		sub(/[ \t]+$/, "", decl)
		if (decl == "")
			continue
		sub(/=[ \t]*\{[^}]*\}.*$/, "", decl)
		sub(/=[ \t]*[^,]*$/, "", decl)
		if (decl !~ /^[A-Za-z_][A-Za-z0-9_]*(\[[^]]*\])*$/)
			continue
		name = decl
		count = 1
		unknown = 0
		while (match(decl, /\[([^]]*)\]/)) {
			dims = substr(decl, RSTART + 1, RLENGTH - 2)
			if (dims ~ /^[0-9]+$/)
				count = count * dims
			else
				unknown = 1
			decl = substr(decl, 1, RSTART - 1) substr(decl, RSTART + RLENGTH)
		}
		if (unknown)
			count = "?"
		if (kind == "WRAP") {
			printf "WRAP %s %s %d\n", sname[depth], file, line
			return
		}
		printf "%s %s %s %s %d\n", kind, type, count, file, line
	}
}

# One piece of a line, without its braces.
function handle(seg) {
	if (seg == "")
		return
	if (declbuf != "") {
		declbuf = declbuf " " seg
		if (declbuf ~ /;/) {
			parse_decl(declbuf, FILENAME, FNR)
			declbuf = ""
		}
		return
	}
	if (depth > 0 && ctx[depth] != "s" &&
	    seg ~ /(struct|union)[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*$/) {
		# The type name ends the line: the declarator is on the next one.
		declbuf = seg
		return
	}
	if (seg ~ /(struct|union)[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]+/)
		parse_decl(seg, FILENAME, FNR)
}

function split_line(   rest, ch, before, pos) {
	rest = $0
	while (match(rest, /[{}]/)) {
		ch = substr(rest, RSTART, 1)
		before = substr(rest, 1, RSTART - 1)
		pos = RSTART
		handle(before)
		if (ch == "{") {
			if (before ~ /(^|[^A-Za-z0-9_])(struct|union)[ \t]+([A-Za-z_][A-Za-z0-9_]*[ \t]*)?$/) {
				ctx[++depth] = "s"
				if (match(before, /(struct|union)[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*$/)) {
					sname[depth] = substr(before, RSTART, RLENGTH)
					sub(/^(struct|union)[ \t]+/, "", sname[depth])
					sub(/[ \t]+$/, "", sname[depth])
				} else {
					sname[depth] = ""
				}
			} else {
				ctx[++depth] = "f"
				sname[depth] = ""
			}
		} else if (depth > 0) {
			depth--
		}
		rest = substr(rest, pos + 1)
	}
	handle(rest)
}

FNR == 1 {
	# The depth is per file: a file that ends inside a body must not
	# decide what the next file means.
	depth = 0
	declbuf = ""
}

{
	split_line()
}
AWKEOF

# frees.awk prints:
#   POINTER FILE FUNCTION EXITS UNACCOUNTED
# EXITS is the number of ways out of the function that come after the
# allocation, and UNACCOUNTED is the number of those that neither free the
# allocation nor hand it over.  A free counts for the block it is in and
# for the blocks inside it, because a return that leaves the block still
# runs the code that came before it; but a free that is the body of a
# conditional statement counts for nothing, because the path that does not
# take it runs no free.  A hand-over is a store through an output parameter
# or a returned pointer, and nothing else: an assignment to another local
# is not a hand-over.
cat > "$W/frees.awk" <<'AWKEOF'
function balance(text,   n, i, c, b) {
	n = length(text)
	b = 0
	for (i = 1; i <= n; i++) {
		c = substr(text, i, 1)
		if (c == "(")
			b++
		else if (c == ")")
			b--
	}
	return (b)
}

function finish_signature(   s, name) {
	delete outparam
	s = sigbuf
	fname = s
	if (match(fname, /[A-Za-z_][A-Za-z0-9_]*[ \t]*\(/)) {
		fname = substr(fname, RSTART, RLENGTH)
		sub(/[ \t]*\($/, "", fname)
	} else {
		fname = "?"
	}
	while (match(s, /\*\*[ \t]*[A-Za-z_][A-Za-z0-9_]*/)) {
		name = substr(s, RSTART, RLENGTH)
		sub(/^\*\*[ \t]*/, "", name)
		outparam[name] = 1
		s = substr(s, RSTART + RLENGTH)
	}
}

# The allocation is accounted for when as many of its allocations have been
# freed or handed over on this path as were made.
function account(name,   d, frees) {
	frees = 0
	for (d = depth; d >= 1; d--)
		frees += blkfree[bid[d], name]
	return (frees >= nalloc[name])
}

function is_return(text) {
	return (text ~ /(^|[^A-Za-z0-9_])return([^A-Za-z0-9_]|$)/)
}

function segment(text,   name, lhs, rhs, head, body, conditional) {
	# A control statement without braces makes the statement that follows
	# it conditional: the path that does not take it runs no free.
	conditional = cond_next
	cond_next = 0
	if (match(text, /(^|[^A-Za-z0-9_])(if|else|while|for)[ \t]*(\([^)]*\))?[ \t]*/)) {
		head = substr(text, 1, RLENGTH)
		body = substr(text, RLENGTH + 1)
		if (body !~ /^\{/) {
			cond_next = 1
			if (body ~ /free[ \t]*\(/)
				conditional = 1
		}
	}
	if (match(text, /[ \t]*=[ \t]*malloc[ \t]*\(/)) {
		# The name is the last identifier before the "=".  A member
		# of another object ("plan->masks") is not a local of this
		# function and is not followed here.
		head = substr(text, 1, RSTART)
		if (head !~ /->/) {
			sub(/[ \t]+$/, "", head)
			if (match(head, /[A-Za-z_][A-Za-z0-9_]*$/)) {
				name = substr(head, RSTART, RLENGTH)
				nalloc[name]++
				norder[++nalloc_n] = name
			}
		}
	}
	if (match(text, /free[ \t]*\([ \t]*[A-Za-z_][A-Za-z0-9_]*[ \t]*,/)) {
		name = substr(text, RSTART, RLENGTH)
		sub(/^free[ \t]*\([ \t]*/, "", name)
		sub(/[ \t]*,.*$/, "", name)
		if ((name in nalloc) && !conditional)
			blkfree[bid[depth], name]++
	}
	if (match(text, /\*[ \t]*([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[ \t]*([A-Za-z_][A-Za-z0-9_]*)[ \t]*;/)) {
		lhs = substr(text, RSTART, RLENGTH)
		sub(/^\*[ \t]*/, "", lhs)
		sub(/[ \t]*=.*$/, "", lhs)
		rhs = substr(text, RSTART, RLENGTH)
		sub(/^.*=[ \t]*/, "", rhs)
		sub(/[ \t]*;.*$/, "", rhs)
		if ((rhs in nalloc) && (lhs in outparam) && !conditional)
			blkfree[bid[depth], rhs]++
	}
	if (is_return(text)) {
		# A returned pointer is handed to the caller: "return p;" and
		# "return (p);" are both a hand-over.
		if (match(text, /return[ \t]*\(*[ \t]*([A-Za-z_][A-Za-z0-9_]*)[ \t]*\)*[ \t]*;/)) {
			rhs = substr(text, RSTART, RLENGTH)
			sub(/^return[ \t]*\(*[ \t]*/, "", rhs)
			sub(/[ \t]*\)*[ \t]*;.*$/, "", rhs)
			if (rhs in nalloc)
				blkfree[bid[depth], rhs]++
		}
		for (name in nalloc) {
			nret[name]++
			if (!account(name))
				unaccounted[name]++
		}
	}
	if (depth == 1 && text !~ /^[ \t]*$/)
		tail_is_return = is_return(text)
	if (text ~ /for[ \t]*\([ \t]*;[ \t]*;[ \t]*\)/)
		infinite = 1
}

function split_line(   rest, ch, before, pos) {
	rest = $0
	while (match(rest, /[{}]/)) {
		ch = substr(rest, RSTART, 1)
		before = substr(rest, 1, RSTART - 1)
		pos = RSTART
		segment(before)
		if (ch == "{") {
			depth++
			bid[depth] = ++nextbid
		} else {
			depth--
		}
		rest = substr(rest, pos + 1)
	}
	segment(rest)
}

function report(   i, name) {
	for (i = 1; i <= nalloc_n; i++) {
		name = norder[i]
		printf "%s %s %s %d %d\n", name, FILENAME, fname,
		    nret[name] + 0, unaccounted[name] + 0
	}
}

FNR == 1 {
	# The depth is per file: a file that ends inside a body must not
	# decide what the next file means.
	depth = 0
	sigbuf = ""
	infunc = 0
}

{
	if (infunc == 0) {
		if (sigbuf != "") {
			sigbuf = sigbuf " " $0
			if (balance(sigbuf) <= 0) {
				finish_signature()
				sigbuf = ""
			}
		} else if ($0 ~ /^[A-Za-z_][A-Za-z0-9_]*[ \t]*\(/ && $0 !~ /;[ \t]*$/) {
			sigbuf = $0
			if (balance(sigbuf) <= 0) {
				finish_signature()
				sigbuf = ""
			}
		}
		if ($0 ~ /^\{$/) {
			infunc = 1
			depth = 1
			bid[1] = ++nextbid
			nalloc_n = 0
			tail_is_return = 0
			infinite = 0
			cond_next = 0
			delete nalloc
			delete nret
			delete unaccounted
		}
		next
	}
	if ($0 ~ /^\}$/) {
		# Falling off the end is a way out too, unless the function
		# ends with a return or never returns at all.
		if (!tail_is_return && !infinite) {
			for (name in nalloc) {
				nret[name]++
				if (!account(name))
					unaccounted[name]++
			}
		}
		report()
		infunc = 0
		depth = 0
		sigbuf = ""
		next
	}
	split_line()
}
AWKEOF

# kapi_locals DIR: the KAPI structures DIR declares by value in a function.
kapi_locals() {
	awk -f "$W/locals.awk" "$1"/*.c "$1"/*.h 2>/dev/null |
	    awk '$1 == "KAPI"' | sort -u
}

# body NAME FILE: the text of the function NAME (from its name line to the
# closing brace in column one).
body() {
	awk -v n="$1" '$0 ~ "^" n "\\(" { on = 1 } on { print } on && /^}/ { exit }' "$2"
}

# failure_branch FILE: the text of the branch that runs when the KAPI
# table cannot be filled.
failure_branch() {
	awk '
		/if \(nvKmsKapiGetFunctionsTable/ { on = 1; next }
		on && /^[ \t]*\}$/ { exit }
		on { print }
	' "$1"
}

# --- (a) the limit is a named constant -------------------------------------
LIMIT=$(sed -n "s/^#define[[:space:]]*${LIMIT_NAME}[[:space:]]*\([0-9][0-9]*\).*/\1/p" "$GUARD")
if [ -n "$LIMIT" ]; then
	ok "the stack limit is the named constant $LIMIT_NAME ($LIMIT bytes)"
else
	bad "$LIMIT_NAME is not defined in $GUARD"
	LIMIT=0
fi

# The structures the guard header keeps on the stack.
LIST=$(sed -n 's/.*_Static_assert(sizeof(struct \(NvKmsKapi[A-Za-z0-9_]*\)).*/\1/p' \
    "$GUARD" | sort -u | tr '\n' ' ')
if [ -n "$LIST" ]; then
	ok "the guard header asserts $(echo "$LIST" | tr '\n' ' ')"
else
	bad "the guard header asserts no KAPI structure"
fi

# --- (b) every KAPI structure on the stack is on the list ------------------
USED=$(kapi_locals "$SRC" | awk '{print $2}' | sort -u | tr '\n' ' ')
miss=
for t in $USED; do
	case " $LIST " in
	*" $t "*) ;;
	*) miss="$miss $t" ;;
	esac
done
if [ -z "$miss" ]; then
	ok "every KAPI structure on the stack is on the guard's list"
else
	bad "these KAPI structures are on the stack without a guard:$miss"
fi
stale=
for t in $LIST; do
	case " $USED " in
	*" $t "*) ;;
	*) stale="$stale $t" ;;
	esac
done
if [ -z "$stale" ]; then
	ok "every structure on the guard's list is one the module declares"
else
	bad "the guard's list names structures the module does not declare:$stale"
fi

# --- (c) a wrapper structure never sits on the stack -----------------------
WRAPS=$(awk -f "$W/locals.awk" "$SRC"/*.c "$SRC"/*.h 2>/dev/null |
    awk '$1 == "WRAP" { print $2 }' | sort -u | tr '\n' ' ')
if [ -n "$WRAPS" ]; then
	ok "the module structures that hold a KAPI structure are: $WRAPS"
else
	bad "no module structure holds a KAPI structure: the scan is broken"
fi
wrapped=$(awk -v wrappers="$WRAPS" -f "$W/locals.awk" "$SRC"/*.c "$SRC"/*.h 2>/dev/null |
    awk '$1 == "USE"' | sort -u)
if [ -z "$wrapped" ]; then
	ok "no structure that holds a KAPI structure is declared by value in a function"
else
	bad "these structures hold a KAPI structure and sit on the stack:$wrapped"
fi

# --- (d) the sizes, measured from the driver's own header -----------------
if [ -f "$KAPIINC/nvkms-kapi.h" ]; then
	{
		echo '#include <stdio.h>'
		echo '#include <nvkms-kapi.h>'
		echo 'int main(void) {'
		grep '^struct NvKmsKapi[A-Za-z0-9_]* {' "$KAPIINC/nvkms-kapi.h" |
		    sed -e 's/^struct \(NvKmsKapi[A-Za-z0-9_]*\) {.*/\1/' | sort -u |
		    while read -r _t; do
			echo "	printf(\"$_t %zu\\n\", sizeof(struct $_t));"
		    done
		echo '	return (0); }'
	} > "$W/probe.c"
	if cc -std=gnu11 -w -I"$KAPIINC" -o "$W/probe" "$W/probe.c" 2>"$W/probe.err"; then
		"$W/probe" > "$W/sizes"
		kapi_locals "$SRC" > "$W/kapi-locals"
		big=
		unknown=
		while read -r kind type count file line; do
			[ "$kind" = "KAPI" ] || continue
			s=$(awk -v n="$type" '$1 == n { print $2 }' "$W/sizes")
			case "$count" in
			'' | *[!0-9]*)
				unknown="$unknown $type($count objects, $file:$line)"
				continue
				;;
			esac
			if [ -z "$s" ]; then
				unknown="$unknown $type($file:$line)"
				continue
			fi
			total=$((s * count))
			if [ "$total" -gt "$LIMIT" ]; then
				big="$big $type($total bytes = $s x $count, $file:$line)"
			fi
		done < "$W/kapi-locals"
		if [ -z "$big" ]; then
			ok "every KAPI structure on the stack is at or below $LIMIT bytes"
		else
			bad "these KAPI structures are larger than $LIMIT bytes and sit on the stack:$big"
		fi
		if [ -n "$unknown" ]; then
			bad "the size of these stack structures is not known:$unknown"
		fi
		guard_bad=
		for t in $LIST; do
			s=$(awk -v n="$t" '$1 == n { print $2 }' "$W/sizes")
			if [ -z "$s" ]; then
				bad "the guard's list names $t, which the driver header does not define"
				guard_bad=1
			elif [ "$s" -gt "$LIMIT" ]; then
				bad "the guard lets $t ($s bytes) onto the stack: the limit is $LIMIT bytes"
				guard_bad=1
			fi
		done
		if [ -z "$guard_bad" ]; then
			ok "the guard's own structures fit the limit in the driver's header"
		fi
	else
		bad "the size probe does not compile: $(head -3 "$W/probe.err" | tr '\n' ' ')"
	fi
fi

# --- (e) the guard bites, and says what to do ------------------------------
if [ -f "$KAPIINC/nvkms-kapi.h" ]; then
	mkdir -p "$W/guard"
	sed "s/^#define[[:space:]]*${LIMIT_NAME}[[:space:]]*[0-9][0-9]*/#define $LIMIT_NAME 1/" \
	    "$GUARD" > "$W/guard/nvidia_console_kapi_guard.h"
	grep -q "^#define $LIMIT_NAME 1$" "$W/guard/nvidia_console_kapi_guard.h" ||
	    bad "the one byte guard copy was not written"
	cat > "$W/guard/probe.c" <<'PROBEEOF'
#include "nvidia_console_kapi_guard.h"
int main(void) { return (0); }
PROBEEOF
	if cc -std=gnu11 -w -I"$W/guard" -I"$KAPIINC" -c "$W/guard/probe.c" \
	    -o "$W/guard/probe.o" 2>"$W/guard/err"; then
		bad "the guard header compiles with a one byte limit: its assertions do not bite"
	else
		ok "the guard header refuses a one byte limit (its assertions bite)"
		if grep -q "$LIMIT_NAME" "$W/guard/err" && grep -qi "heap" "$W/guard/err"; then
			ok "the guard's diagnostic names the limit and says to use the heap"
		else
			bad "the guard's diagnostic does not name the limit and the heap"
		fi
	fi
fi

# --- (f) every allocation is accounted for --------------------------------
unc=
while read -r ptr file fn exits bad_exits; do
	[ -n "$ptr" ] || continue
	if [ "$bad_exits" -ne 0 ]; then
		unc="$unc $(basename "$file"):$fn/$ptr ($exits ways out)"
	fi
done <<EOF
$(awk -f "$W/frees.awk" "$SRC/nvidia_console.c" "$SRC"/nvc_*.c)
EOF
if [ -z "$unc" ]; then
	ok "every heap allocation is freed or handed over on every way out"
else
	bad "these allocations are not accounted for on every way out:$unc"
fi

# --- (g) a refused provider leaves no half-filled table -------------------
if failure_branch "$SRC/nvidia_console.c" |
    grep -q 'memset(&nvc_kapi, 0, sizeof(nvc_kapi));'; then
	ok "a refused provider empties the function table again"
else
	bad "a refused provider leaves a half-filled function table"
fi

# --- (h) the controls -----------------------------------------------------
# The old code kept the mode-set request in a stack frame.
mkdir -p "$W/old"
sed 's/^\tstruct NvKmsKapiRequestedModeSetConfig \*config;$/\tstruct NvKmsKapiRequestedModeSetConfig config;/' \
    "$SRC/nvc_modeset.c" > "$W/old/nvc_modeset.c"
if grep -q 'struct NvKmsKapiRequestedModeSetConfig config;' "$W/old/nvc_modeset.c"; then
	ok "the control copy really holds the old stack request"
else
	bad "the control copy does not hold the old stack request"
fi
old_used=$(kapi_locals "$W/old" | awk '{print $2}' | sort -u | tr '\n' ' ')
old_miss=
for t in $old_used; do
	case " $LIST " in
	*" $t "*) ;;
	*) old_miss="$old_miss $t" ;;
	esac
done
if [ -n "$old_miss" ]; then
	ok "the old stack request is caught:$old_miss"
else
	bad "the old stack request was not caught"
fi

# A declaration in any form must be found: qualified, an array of any
# depth, split over two lines.
mkdir -p "$W/forms"
cat > "$W/forms/forms.c" <<'FORMSEOF'
static void
nvc_forms(void)
{
	const struct NvKmsKapiRequestedModeSetConfig qualified;
	struct NvKmsKapiRequestedModeSetConfig array[2];
	struct NvKmsKapiRequestedModeSetConfig deep[2][2];
	struct NvKmsKapiRequestedModeSetConfig
	    split;

	(void)qualified;
	(void)array;
	(void)deep;
	(void)split;
}
FORMSEOF
forms=$(kapi_locals "$W/forms" | awk '{print $2}' | sort -u | tr '\n' ' ')
if [ "$forms" = "NvKmsKapiRequestedModeSetConfig " ]; then
	ok "a qualified, an array, a deep array and a split declaration are all found"
else
	bad "the declaration forms are not all found: [$forms]"
fi

# A wrapper that holds a KAPI structure must not sit on the stack.
mkdir -p "$W/wrap"
cat > "$W/wrap/wrapper.c" <<'WRAPEOF'
struct nvc_bundle {
	struct NvKmsKapiRequestedModeSetConfig request;
};

static void
nvc_bundle_local(void)
{
	struct nvc_bundle bundle;

	(void)bundle;
}
WRAPEOF
wrap_used=$(awk -v wrappers="nvc_bundle" -f "$W/locals.awk" "$W/wrap/wrapper.c" |
    awk '$1 == "USE"' | sort -u)
if [ -n "$wrap_used" ]; then
	ok "a wrapper that holds a KAPI structure on the stack is caught:$wrap_used"
else
	bad "a wrapper that holds a KAPI structure on the stack was not caught"
fi

# A dropped free must be caught.
mkdir -p "$W/leak"
sed 's/^\tfree(config, M_NVIDIA_CONSOLE);$//' "$SRC/nvc_modeset.c" \
    > "$W/leak/nvc_modeset.c"
if cmp -s "$SRC/nvc_modeset.c" "$W/leak/nvc_modeset.c"; then
	bad "the control copy dropped no free: the control proves nothing"
else
	ok "the control copy really dropped a free"
fi
leak=$(awk -f "$W/frees.awk" "$W/leak/nvc_modeset.c" | awk '$5 != 0 {print $3 "/" $1}')
if [ -n "$leak" ]; then
	ok "a dropped free is caught:$leak"
else
	bad "a dropped free was not caught"
fi

# A function that leaks and returns without a value must be caught too.
mkdir -p "$W/void"
cat > "$W/void/voidleak.c" <<'VOIDEOF'
#include <sys/param.h>

static void
nvc_void_leak(void)
{
	void *p = malloc(1, M_NVIDIA_CONSOLE, M_WAITOK);

	(void)p;
	return;
}
VOIDEOF
voidleak=$(awk -f "$W/frees.awk" "$W/void/voidleak.c" | awk '$5 != 0 {print $3 "/" $1}')
if [ -n "$voidleak" ]; then
	ok "a void function that leaks is caught:$voidleak"
else
	bad "a void function that leaks was not caught"
fi

# A free that only runs on one path does not account for the others.
mkdir -p "$W/cond"
cat > "$W/cond/condleak.c" <<'CONDEOF'
#include <sys/param.h>

static void
nvc_cond_leak(int flag)
{
	void *p = malloc(1, M_NVIDIA_CONSOLE, M_WAITOK);

	if (flag)
		free(p, M_NVIDIA_CONSOLE);
	return;
}
CONDEOF
condleak=$(awk -f "$W/frees.awk" "$W/cond/condleak.c" | awk '$5 != 0 {print $3 "/" $1}')
if [ -n "$condleak" ]; then
	ok "a free that only runs on one path is caught:$condleak"
else
	bad "a free that only runs on one path was not caught"
fi

# A provider without the cleanup must be caught.
mkdir -p "$W/noclean"
awk '
	/if \(nvKmsKapiGetFunctionsTable/ { after = 1 }
	after && /memset\(&nvc_kapi, 0, sizeof\(nvc_kapi\)\);/ { next }
	{ print }
' "$SRC/nvidia_console.c" > "$W/noclean/nvidia_console.c"
if failure_branch "$W/noclean/nvidia_console.c" |
    grep -q 'memset(&nvc_kapi, 0, sizeof(nvc_kapi));'; then
	bad "a provider without the cleanup was not caught"
else
	ok "a provider without the cleanup is caught"
fi

[ "$FAIL" -eq 0 ] || exit 1
if [ ! -f "$KAPIINC/nvkms-kapi.h" ]; then
	echo "$SKIP"
	exit 77
fi
echo "ok   nvidia_console stack test suite"
exit 0
