#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_trust_test.sh - the one trust check of the application compatibility kit (Track #2375, tests/app-compat/lib/
# path-trust.sh): a directory the run writes into is trusted when it and every ancestor belong to root, the runner or the
# user who asked the runner to become root, and none is writable by group or others (a sticky directory excepted).
#   (a) the operator's own tree is accepted (as the runner, and as root run by that operator through doas); a directory
#       another user owns, and one owned by the operator when nobody says who the operator is, are refused naming it
#   (b) a group-writable or world-writable ancestor is refused naming it; a sticky world-writable one is accepted
#   (c) run.sh refuses -o under an unsafe ancestor at the start with exit 2, naming it; a relative path is refused
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_trust_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

trust() { # PATH: the answer of the check, with the lib sourced the way run.sh does
	( HERE=$KIT; export HERE; . "$KIT/lib/words.sh"; . "$KIT/lib/path-trust.sh"; path_trust_problem "$1" )
}
mkdir -p "$W/own/a/b"
[ -z "$(trust "$W/own/a/b")" ] && ok "a: the runner's own tree is accepted" || bad "a: refused: $(trust "$W/own/a/b")"
# a fake stat and id: the owner of one directory is another user; the runner is root
mkdir -p "$W/bin-t"
cat > "$W/bin-t/stat" <<'EOF2'
#!/bin/sh
case $2 in %Lp|%p) exec /usr/bin/stat "$@" ;; esac
case $3 in "$FK_FOREIGN") echo "$FK_OWNER" ;; *) echo root ;; esac
EOF2
cat > "$W/bin-t/id" <<'EOF2'
#!/bin/sh
[ "$1" = -un ] && { echo root; exit 0; }
exec /usr/bin/id "$@"
EOF2
chmod 755 "$W/bin-t"/*
export FK_FOREIGN=$W/own/a FK_OWNER=alice
PATH=$W/bin-t:$PATH trust "$W/own/a/b" > "$W/a2.out"
expect_in "a: a directory another user owns is refused, naming it" "$W/a2.out" "^$W/own/a is owned by alice, not root"
DOAS_USER=alice PATH=$W/bin-t:$PATH trust "$W/own/a/b" > "$W/a3.out"
[ -z "$(cat "$W/a3.out")" ] && ok "a: the tree of the operator who ran doas is accepted (DOAS_USER)" || bad "a: the operator's tree was refused: $(cat "$W/a3.out")"
SUDO_USER=alice PATH=$W/bin-t:$PATH trust "$W/own/a/b" > "$W/a4.out"
[ -z "$(cat "$W/a4.out")" ] && ok "a: and the tree of the user who ran sudo (SUDO_USER)" || bad "a: the sudo user's tree was refused"
DOAS_USER=bob PATH=$W/bin-t:$PATH trust "$W/own/a/b" > "$W/a5.out"
expect_in "a: another operator's tree is refused" "$W/a5.out" 'is owned by alice'

# b: the write bits
mkdir -p "$W/gw/x" "$W/ow/x" "$W/st/x"
chmod 775 "$W/gw"
chmod 777 "$W/ow"
chmod 1777 "$W/st"
trust "$W/gw/x" > "$W/b1.out"
expect_in "b: a group-writable ancestor is refused, naming it" "$W/b1.out" "^$W/gw is writable by group or others"
trust "$W/ow/x" > "$W/b2.out"
expect_in "b: a world-writable ancestor is refused, naming it" "$W/b2.out" "^$W/ow is writable by group or others"
[ -z "$(trust "$W/st/x")" ] && ok "b: a sticky world-writable ancestor is accepted, as /var/tmp is" || bad "b: a sticky ancestor was refused: $(trust "$W/st/x")"
trust relative/path > "$W/b3.out"
expect_in "b: a relative path is refused" "$W/b3.out" 'not an absolute path'

# c: the runner
printf '%s\n' "$(mrow plain - fk-ok 'fk-ok' exit - works works works)" > "$W/plain.tsv"
run_it c1 "$W/plain.tsv" -P "$W/probe" -C '' -o "$W/gw/out"
expect_rc "c: run.sh refuses -o under a group-writable ancestor with exit 2" "$(rc_of c1)" 2
expect_in "c: and names the directory" "$W/c1.err" "^run.sh: the output directory cannot be trusted: $W/gw is writable by group or others"
[ ! -e "$W/gw/out/results.jsonl" ] && ok "c: and ran nothing" || bad "c: a result was written"
run_it c2 "$W/plain.tsv" -P "$W/probe" -C '' -o "$W/own/out"
expect_rc "c: run.sh accepts -o under the operator's own tree" "$(rc_of c2)" 0

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat trust: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
