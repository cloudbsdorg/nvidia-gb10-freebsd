#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# coverage-name.sh - the fixture of the coverage inventory's checker for the
# shell suites: a file whose label is the label of a check, and a heredoc
# whose body holds a name that is not a check.  The suite of the inventory
# plants a row that names each of them, to prove that the checker takes the
# label of a check and nothing else.
#
# This file is never run: it is a fixture, and it is not a test.

cat <<'EOF'
heredoc_only_name() {
	:
}
EOF

ok "the label of a real check"

# The label of a shell case may be a word that is a keyword of C: the rule
# of the keywords holds for the C files only.
ok "default"

if ok "the label of a check in a condition"; then
	:
fi

# Text inside quotes is no check: this line prints a label, it checks nothing.
echo 'ok "the label of a quoted word"'

# A label the shell expands when the suite runs is no fixed label.
ok "case $kind $spelling: the compiler gets $expected"
