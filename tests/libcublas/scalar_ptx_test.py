# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Checks for the optional native cuBLAS device build."""
from pathlib import Path
import signal
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "lib/libcublas/device"))
from scalar_ptx import scalarize


class Lowering(unittest.TestCase):
    def test_unterminated_vector(self):
        # A missing terminator must not retry every split of the padding.
        def timed_out(signum, frame):
            self.fail("backtracking over vector padding")

        previous = signal.signal(signal.SIGALRM, timed_out)
        timeout_seconds = 2
        padding_bytes = 256 * 1024
        try:
            signal.alarm(timeout_seconds)
            with self.assertRaisesRegex(ValueError, "unsupported vector access"):
                scalarize("ld.global.v2.b32" + " " * padding_bytes + "{%a, %b}, [%p]")
        finally:
            signal.alarm(0)
            signal.signal(signal.SIGALRM, previous)

    def test_pair_offset(self):
        self.assertEqual(scalarize("ld.param.v2.b32 {%a, %b}, [job+8];"),
                         "ld.param.b32 %a, [job+8];\n\tld.param.b32 %b, [job+12];")

    def test_negative_offset(self):
        self.assertEqual(scalarize("ld.v2.b32 {%a, %b}, [%ptr+-4];"),
                         "ld.global.b32 %a, [%ptr+-4];\n\tld.global.b32 %b, [%ptr+0];")

    def test_discard_high(self):
        self.assertEqual(scalarize("mov.b64 {%low, _}, %pair;"),
                         "cvt.u32.u64 %low, %pair;")

    def test_address_space(self):
        # both directions of the conversion, for the window of a thread's
        # local memory and for shared memory (also the cluster form)
        for op in ("cvta.local.u64 %p, %q;", "cvta.to.local.u64 %p, %q;",
                   "cvta.shared.u64 %p, %q;", "cvta.to.shared.u64 %p, %q;",
                   "cvta.to.shared::cluster.u64 %p, %q;"):
            with self.subTest(op=op), self.assertRaises(ValueError):
                scalarize(op + " ld.b32 %a, [%p];")

    def test_global_conversion_stays(self):
        # a pointer into a device allocation is what the lowering assumes
        text = "cvta.to.global.u64 %p, %q; ld.b32 %a, [%p];"
        self.assertIn("cvta.to.global.u64 %p, %q;", scalarize(text))

    def test_ordered_comparison(self):
        self.assertEqual(scalarize("setp.nan.f64 %p, %d, %d;"),
                         "setp.eq.f64 %p, %d, %d; not.pred %p, %p;")
        other = "setp.nan.f64 %p, %a, %b;"
        self.assertEqual(scalarize(other), other)

    def test_split(self):
        output = scalarize("mov.b64 {_, %high}, %pair;")
        self.assertIn("shr.u64 %cb_high64, %pair, 32;", output)
        self.assertNotIn("_,", output)

    def test_low_byte(self):
        self.assertEqual(scalarize("prmt.b32 %a, %b, 0, 0x7770U;"),
                         "shr.u32 %a, %b, 0; and.b32 %a, %a, 255;")

    def test_other_spaces(self):
        for op in ("ld.local.b32 %a, [%p];", "st.local.b32 [%p], %a;"):
            with self.subTest(op=op), self.assertRaises(ValueError):
                scalarize(op)

    def test_vector(self):
        text = scalarize("ld.v4.b32 {%a, %b, %c, %d}, [%p];")
        self.assertEqual(text.count("ld.global.b32"), 4)
        self.assertIn("%d, [%p+12]", text)

    def test_store(self):
        self.assertEqual(scalarize("st.v2.b32 [%ptr], {%a, %b};"),
                         "st.global.b32 [%ptr], %a; st.global.b32 [%ptr+4], %b;")


if __name__ == "__main__":
    unittest.main()
