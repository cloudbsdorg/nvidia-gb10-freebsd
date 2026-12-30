#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# The object cache of the suites that build test programs from the sources of a
# library (cc_cache.sh, par_frame.sh), tried with fake compilers: the compiler
# is part of the key of an object, a directory that is named is kept to its
# size and two suites on one directory do not hurt each other.
#   CC_CACHE_SCRIPT   the script to try (default: cc_cache.sh next to this file);
#                     the test of the key fails on a script that lacks the compiler
# TMPDIR must name an existing scratch directory.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SCRIPT=${CC_CACHE_SCRIPT:-$HERE/cc_cache.sh}
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/cc-cache-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

MB=1048576
OLD_STAMP=202001010000
SOURCE_ROUNDS=6
COMPILE_SECONDS=0.05

# make_cc FILE MARK: a compiler that writes MARK and the text of the source into
# its object, writes a line to $COUNT for each object, and links by joining.
make_cc() {
	cat >"$1" <<EOF
#!/bin/sh
for a; do [ "\$a" = --version ] && { echo "fake cc $2"; exit 0; }; done
mode=link out= src=
for a; do case \$a in -E) mode=pre ;; -c) mode=obj ;; esac; done
while [ \$# -gt 0 ]; do
	case \$1 in -o) out=\$2; shift ;; *.c) src=\$1; files="\$files \$1" ;; *.o) files="\$files \$1" ;; esac
	shift
done
case \$mode in
pre) cat "\$src" ;;
obj) sleep $COMPILE_SECONDS; echo x >>"\$COUNT"; { echo "obj $2"; cat "\$src"; } >"\$out" ;;
link) cat \$files >"\$out" ;;
esac
EOF
	chmod 755 "$1"
}
COUNT=$W/count
export COUNT
: >"$COUNT"
count() { wc -l <"$COUNT" | tr -d ' '; }
printf 'int one;\n' >"$W/lib1.c"
printf 'int two;\n' >"$W/lib2.c"
printf 'int test;\n' >"$W/test.c"
mkdir -p "$W/other"
printf 'int other;\n' >"$W/other/lib1.c"

# build [FLAGS]: the program of one test with the two library sources; the cache
# is the script in front of the compiler named by CC_CACHE_REAL.
build() {
	CC_CACHE_NAMES=" lib1.c lib2.c " CC_CACHE_SKIP=$W/other CC_CACHE_FANOUT=2 \
	    sh "$SCRIPT" "$@" "$W/test.c" "$W/lib1.c" "$W/lib2.c" -o "$W/prog"
}
CC_CACHE_DIR=$W/cache
mkdir -p "$CC_CACHE_DIR"
export CC_CACHE_DIR

# ---- the key holds the compiler ---------------------------------------------
make_cc "$W/cc-a" A
CC_CACHE_REAL=$W/cc-a
export CC_CACHE_REAL
build -DX=1
expect_rc "a program is built through the cache" "$?" 0
[ "$(grep -c '^obj A' "$W/prog")" -eq 2 ] && [ "$(count)" -eq 2 ]
expect_rc "the two library sources are compiled, once each" "$?" 0
build -DX=1
[ "$(count)" -eq 2 ]
expect_rc "the same flags and sources again compile nothing" "$?" 0
build -DX=2
[ "$(count)" -eq 4 ]
expect_rc "other flags make other objects" "$?" 0
make_cc "$W/cc-b" B
CC_CACHE_REAL=$W/cc-b
build -DX=1
rc=$?
[ "$rc" -eq 0 ] && [ "$(grep -c '^obj B' "$W/prog")" -eq 2 ] && ! grep -q '^obj A' "$W/prog"
expect_rc "another compiler on the same directory gets no object of the first" "$?" 0
CC_CACHE_REAL=$W/cc-a
make_cc "$W/cc-a" A2
printf '# a compiler of another release\n' >>"$W/cc-a"
build -DX=1
[ "$(grep -c '^obj A2' "$W/prog")" -eq 2 ] && ! grep -q '^obj A$' "$W/prog"
expect_rc "the same path with another compiler in it gets no object of the old one" "$?" 0
[ "$(count)" -eq 8 ]
expect_rc "each of the three compilers made its own two objects" "$?" 0
build -DX=1
[ "$(count)" -eq 8 ]
expect_rc "the objects of the new compiler are then used" "$?" 0

# ---- a source that sits in the directory of the tests is no library's ---------
sh "$SCRIPT" -DX=1 "$W/other/lib1.c" "$W/lib2.c" -o "$W/prog2" 2>/dev/null
CC_CACHE_NAMES=" lib1.c lib2.c " CC_CACHE_SKIP=$W/other sh "$SCRIPT" "$W/other/lib1.c" -o "$W/prog3"
grep -q 'int other' "$W/prog3" && ! grep -q '^obj' "$W/prog3"
expect_rc "a source in the skipped directory goes to the compiler as it is" "$?" 0

# ---- a change in a header or in a source is never hidden ---------------------
# Three library sources of this test (a.c, b.c, c.c) read the header val.h from
# an include directory and c.c reads one header more; the real compiler is behind
# a counter, so the number of real compiles of library sources is known.  What
# changed in the preprocessed text of a source is compiled again, what did not is
# taken from the cache, and the program shows the value that is in the headers.
H=$W/hdr
mkdir -p "$H/inc" "$H/mut"
printf '#define VAL 1\n' >"$H/inc/val.h"
printf '#define ONLYC 5\n' >"$H/inc/only_c.h"
printf '#include "val.h"\nint a(void) { return VAL; }\n' >"$H/a.c"
printf '#include "val.h"\nint b(void) { return VAL * 10; }\n' >"$H/b.c"
printf '#include "val.h"\n#include "only_c.h"\nint c(void) { return VAL * 100 + ONLYC; }\n' >"$H/c.c"
printf '#include <stdio.h>\nint a(void); int b(void); int c(void);\nint main(void) { printf("%%d\\n", a() + b() + c()); return 0; }\n' >"$H/main.c"
cat >"$H/counting-cc" <<EOF
#!/bin/sh
for a; do [ "\$a" = -c ] && echo x >>"$H/compiles"; done
exec /usr/bin/cc "\$@"
EOF
chmod 755 "$H/counting-cc"
: >"$H/compiles"
hdr_compiles() { wc -l <"$H/compiles" | tr -d ' '; }
# hdr_build DIR: the program from the sources in DIR; prints what it prints
hdr_build() {
	: >"$H/compiles"
	CC_CACHE_REAL=$H/counting-cc CC_CACHE_DIR=$H/cache CC_CACHE_NAMES=" a.c b.c c.c " \
	    CC_CACHE_SKIP=$H/none CC_CACHE_FANOUT=3 \
	    sh "$SCRIPT" -I"$H/inc" "$H/main.c" "$1/a.c" "$1/b.c" "$1/c.c" -o "$H/prog" || return 1
	"$H/prog"
}
mkdir -p "$H/cache"
[ "$(hdr_build "$H")" = 116 ] && [ "$(hdr_compiles)" -eq 3 ]
expect_rc "three sources and a header: three real compiles, the program holds the header" "$?" 0
[ "$(hdr_build "$H")" = 116 ] && [ "$(hdr_compiles)" -eq 0 ]
expect_rc "the same again compiles nothing" "$?" 0
printf '#define VAL 2\n' >"$H/inc/val.h"
[ "$(hdr_build "$H")" = 227 ] && [ "$(hdr_compiles)" -eq 3 ]
expect_rc "a wrong value in the header all three sources read: three real compiles, the program shows it" "$?" 0
printf '#define VAL 1\n' >"$H/inc/val.h"
[ "$(hdr_build "$H")" = 116 ] && [ "$(hdr_compiles)" -eq 0 ]
expect_rc "the header put back gets the objects of the first build back, nothing is compiled" "$?" 0
printf '#define ONLYC 6\n' >"$H/inc/only_c.h"
[ "$(hdr_build "$H")" = 117 ] && [ "$(hdr_compiles)" -eq 1 ]
expect_rc "a header only one source reads: one real compile, the program shows it" "$?" 0
printf '#define ONLYC 5\n' >"$H/inc/only_c.h"
cp "$H/a.c" "$H/b.c" "$H/c.c" "$H/mut/"
printf '#include "val.h"\nint b(void) { return VAL * 10 + 7; }\n' >"$H/mut/b.c"
[ "$(hdr_build "$H/mut")" = 123 ] && [ "$(hdr_compiles)" -eq 1 ]
expect_rc "a mutant source of the same file name in another directory: one real compile, it gets its own object" "$?" 0
[ "$(hdr_build "$H")" = 116 ] && [ "$(hdr_compiles)" -eq 0 ]
expect_rc "the original source then gets the original object, never the mutant's" "$?" 0
# A source that no longer preprocesses has the same text after the preprocessor as the
# one that did (the compiler writes the text before it reports the error): it must fail
# the build, not be given the object the working source had.
mkdir -p "$H/broken"
cp "$H/a.c" "$H/b.c" "$H/c.c" "$H/broken/"
printf '#error this source does not preprocess\n' >>"$H/broken/a.c"
hdr_build "$H/broken" >"$H/broken.out" 2>&1
rc=$?
[ "$rc" -ne 0 ] && grep -q 'a.c does not preprocess' "$H/broken.out" && [ "$(hdr_compiles)" -eq 0 ]
expect_rc "a source that does not preprocess fails the build and is not given the object of the one that did" "$?" 0

# ---- a directory that is named is kept to its size ----------------------------
P=$W/prune
mkdir -p "$P"
i=0
for stamp in 202001010000 202001020000 202001030000; do
	i=$((i + 1))
	dd if=/dev/zero of="$P/obj$i.o" bs=$MB count=1 2>/dev/null
	touch -t $stamp "$P/obj$i.o"
done
dd if=/dev/zero of="$P/fresh.o" bs=$MB count=1 2>/dev/null
: >"$P/old.tmp"; touch -t $OLD_STAMP "$P/old.tmp"
: >"$P/new.tmp"
mkdir "$P/key.old" "$P/key.new"; touch -t $OLD_STAMP "$P/key.old"
CC_CACHE_DIR=$P sh "$SCRIPT" --cc-cache-prune 2
rc=$?
expect_rc "the removal of old objects exits 0" "$rc" 0
[ ! -f "$P/obj1.o" ] && [ ! -f "$P/obj2.o" ] && [ -f "$P/obj3.o" ] && [ -f "$P/fresh.o" ]
expect_rc "the objects used longest ago go first, until the size is below the limit" "$?" 0
[ ! -f "$P/old.tmp" ] && [ -f "$P/new.tmp" ] && [ ! -d "$P/key.old" ] && [ -d "$P/key.new" ]
expect_rc "what a killed compile left is removed when it is old, not before" "$?" 0
CC_CACHE_DIR=$P sh "$SCRIPT" --cc-cache-prune 0
[ ! -f "$P/obj3.o" ] && [ -f "$P/fresh.o" ]
expect_rc "an object that was just made is never removed, whatever the limit" "$?" 0
CC_CACHE_DIR=$P sh "$SCRIPT" --cc-cache-prune many >/dev/null 2>&1
expect_rc "a limit that is no number is a usage error" "$?" 2
CC_CACHE_DIR=$P sh "$SCRIPT" --cc-cache-prune >/dev/null 2>&1
expect_rc "no limit is a usage error" "$?" 2
CC_CACHE_GRACE_SECONDS=0 CC_CACHE_DIR=$P sh "$SCRIPT" --cc-cache-prune 0
[ ! -f "$P/fresh.o" ]
expect_rc "with no grace the limit is the limit" "$?" 0

# ---- two suites at the same time on one directory ----------------------------
# Two runs build programs over and over from the same sources (and some of their
# own) while a third removes every object it may; every program must be right.
S=$W/shared
mkdir -p "$S" "$W/r1" "$W/r2"
for r in 1 2; do
	for n in 1 2 3; do printf 'int run%s_%s;\n' "$r" "$n" >"$W/r$r/lib$n.c"; done
	printf 'int common;\n' >"$W/r$r/lib0.c"
done
run_suite() {	# run_suite N
	d=$W/r$1
	bad=0
	n=0
	while [ $n -lt $SOURCE_ROUNDS ]; do
		n=$((n + 1))
		CC_CACHE_DIR=$S CC_CACHE_REAL=$W/cc-b CC_CACHE_FANOUT=3 \
		    CC_CACHE_NAMES=" lib0.c lib1.c lib2.c lib3.c " \
		    sh "$SCRIPT" -DR=$((n % 2)) "$d/lib0.c" "$d/lib1.c" "$d/lib2.c" "$d/lib3.c" \
		    -o "$d/prog" || bad=1
		[ "$(grep -c '^obj B' "$d/prog")" -eq 4 ] && grep -q "int run$1_3" "$d/prog" &&
		    grep -q 'int common' "$d/prog" || bad=1
	done
	echo $bad >"$d/result"
}
run_suite 1 &
p1=$!
run_suite 2 &
p2=$!
(
	while [ ! -f "$W/r1/result" ] || [ ! -f "$W/r2/result" ]; do
		CC_CACHE_GRACE_SECONDS=0 CC_CACHE_DIR=$S sh "$SCRIPT" --cc-cache-prune 0
	done
) &
p3=$!
wait $p1 $p2
wait $p3
[ "$(cat "$W/r1/result")" = 0 ] && [ "$(cat "$W/r2/result")" = 0 ]
expect_rc "two suites on one directory build right programs while objects are removed under them" "$?" 0
CC_CACHE_GRACE_SECONDS=0 CC_CACHE_DIR=$S sh "$SCRIPT" --cc-cache-prune 0
[ "$(ls "$S" | grep -c '\.o$')" -eq 0 ] && ! ls "$S" | grep -q '^key\.'
expect_rc "nothing but the compiler's stamp is left when they are done" "$?" 0

printf '\ncc_cache_test: %d ok, %d FAILED\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
