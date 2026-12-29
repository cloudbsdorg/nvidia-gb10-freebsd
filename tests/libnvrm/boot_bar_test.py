# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Exercise the boot comparison with the single BAR captured on the GB10 host."""
import contextlib
import io
import unittest

from boot_compare import check_bar1

HEADER = "vgapci0@pci15:1:0:0: class=0x030000"
BAR0 = "    bar   [10] = type Prefetchable Memory, range 64, base 0x24000000, size 67108864, enabled"
BAR1 = "    bar   [14] = type Prefetchable Memory, range 64, base 0x340010000000, size 268435456, enabled"


def reported(value):
    return dict(available=value is not None, value=value, source="rm")


class BootBarTest(unittest.TestCase):
    def result(self, layout=BAR0, soc=True, vram=0, size=0):
        device = dict(index=0, capabilities=[dict(name="soc", **reported(soc))],
                      memory=dict(vram_size=reported(vram), bar1_size=reported(size)))
        with contextlib.redirect_stdout(io.StringIO()) as out:
            check_bar1(device, HEADER + "\n" + layout, (HEADER, None))
        return out.getvalue().split()[0]

    def test_shared(self):
        self.assertEqual(self.result(), "PASS")
        for change in (dict(soc=False), dict(soc=None), dict(vram=1),
                       dict(vram=None), dict(size=1), dict(size=None),
                       dict(layout=""), dict(layout=BAR0 + "\n" + BAR1)):
            with self.subTest(change=change):
                self.assertEqual(self.result(**change), "FAIL")

    def test_discrete(self):
        self.assertEqual(self.result(BAR0 + "\n" + BAR1, False, 1, 268435456), "PASS")
        self.assertEqual(self.result(BAR0, False, 1, 268435456), "FAIL")


if __name__ == "__main__":
    unittest.main()
