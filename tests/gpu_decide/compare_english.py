#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# compare_english.py - the english field of every device of a JSON document
# must be the bytes of its text line.
#
# usage: compare_english.py TEXTFILE JSONFILE
import json
import sys


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(argv[1]) as f:
        text = [line.rstrip("\n") for line in f]
    with open(argv[2]) as f:
        doc = json.load(f)
    english = [d["english"] for d in doc["devices"]]
    if text != english:
        print("the text lines: %r" % (text,))
        print("the english fields: %r" % (english,))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
