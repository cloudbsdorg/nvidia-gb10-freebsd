# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Checks for the optional native cuBLAS device build."""
from pathlib import Path
import signal
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "lib/libcublas/device"))
from scalar_ptx import scalarize, split_targets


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

    # The test of a __shared__ array against NULL that clang 23 writes in cublas_matinv.cu (the pivots of the LU factorization): the
    # conversion of the literal null to a shared address, compared with the address of the array.  No shared address leaves.
    SHARED_NULL_TEST = (
        ".visible .entry k()\n{\n"
        "\tmov.b64 \t%rd130, 0;\n\tcvta.to.shared.u64 \t%rd131, %rd130;\n"
        "\tmov.b64 \t%rd132, _ZZ1kvE6pivots;\n\tsetp.ne.b64 \t%p8, %rd132, %rd131;\n\tret;\n}\n")

    def test_shared_array_null_test_is_no_escape(self):
        lowered = scalarize(self.SHARED_NULL_TEST)
        self.assertNotIn("cvta", lowered)
        # the array is not null: the converted null is a value that no shared address has, not 0 (a valid offset)
        self.assertIn("mov.b64 %rd131, 0xffffffffffffffff;", lowered)
        self.assertIn("setp.ne.b64 \t%p8, %rd132, %rd131;", lowered)
        eq = scalarize(self.SHARED_NULL_TEST.replace("setp.ne", "setp.eq"))
        self.assertIn("setp.eq.b64", eq)

    def test_matinv_ptx_of_clang_23(self):
        # four kernels with the same register names: each is judged by its own text
        self.assertEqual(scalarize(self.SHARED_NULL_TEST * 4).count("0xffffffffffffffff"), 4)

    def test_one_address_register_serves_several_null_tests(self):
        # the shape clang 23 writes in cublas_matinv.cu: the address of the array is loaded once and tested six times, each time
        # against a null that has been converted again
        text = (".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tmov.b64 %rd132, _ZZ1kvE6pivots;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n"
                "\tmov.b64 %rd516, 0;\n\tcvta.to.shared.u64 %rd517, %rd516;\n\tsetp.eq.b64 %p145, %rd132, %rd517;\n\tret;\n}\n")
        out = scalarize(text)
        self.assertEqual(out.count("0xffffffffffffffff"), 2)
        self.assertNotIn("cvta", out)

    def test_address_may_index_shared_memory(self):
        # the array is also read and written through its address in shared space: no escape
        text = (".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tmov.b64 %rd132, _ZZ1kvE6pivots;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n"
                "\tadd.s64 %rd861, %rd132, 16;\n\tst.shared.b32 [%rd861+-16], %r271;\n\tld.shared.b32 %r2, [%rd861];\n"
                "\tadd.s64 %rd861, %rd861, 32;\n\tret;\n}\n")
        out = scalarize(text)
        self.assertNotIn("cvta", out)
        self.assertIn("st.shared.b32 [%rd861+-16]", out)

    def test_comments_and_tabs_are_not_code(self):
        head = ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
        # a comment that names an escape, or another load of the address, is no escape and no load
        commented = (head + "\tmov.b64\t%rd132, _ZZ1kvE6tile;\t// st.global.b64 [%rd4], %rd132;\n"
                     "\t/* mov.b64 %rd132, %rd9; */\n\tsetp.ne.b64\t%p8, %rd132, %rd131;\n"
                     "\tadd.s64\t%rd861, %rd132, 16;\n\tst.shared.b32\t[%rd861], %r1;\n\tret;\n}\n")
        out = scalarize(commented)
        self.assertNotIn("cvta.to.shared", out)
        self.assertIn("0xffffffffffffffff", out)

    def test_braced_vector_operands_and_hidden_loads_are_refused(self):
        head = ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
        refused = {
            "a vector copy of the address stored":
                head + "\tmov.b64 %rd132, _ZZ1kvE6tile;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n"
                "\tmov.v2.b64 {%rd200, %rd201}, {%rd132, %rd133};\n\tst.global.v2.b64 [%rd4], {%rd200, %rd201};\n\tret;\n}\n",
            "a vector copy of the address stored by a tab separated store":
                head + "\tmov.b64\t%rd132, _ZZ1kvE6tile;\n\tsetp.ne.b64\t%p8, %rd132, %rd131;\n"
                "\tmov.v2.b64\t{%rd200, %rd201}, {%rd132, %rd133};\n\tst.global.v2.b64\t[%rd4], {%rd200, %rd201};\n\tret;\n}\n",
            "the load of the address only in a comment":
                head + "\t/* mov.b64 %rd132, _ZZ1kvE6tile; */\n\tmov.b64 %rd132, %rd9;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tret;\n}\n",
            "the address stored with a tab":
                head + "\tmov.b64\t%rd132, _ZZ1kvE6tile;\n\tsetp.ne.b64\t%p8, %rd132, %rd131;\n\tst.global.b64\t[%rd4], %rd132;\n\tret;\n}\n",
        }
        for name, text in refused.items():
            with self.subTest(name):
                with self.assertRaisesRegex(ValueError, "mixed address spaces"):
                    scalarize(text)

    def test_shared_address_escape_is_refused(self):
        refused = {
            "a shared address made generic and stored":
                ".visible .entry k()\n{\n\tmov.b64 %rd1, _ZZ1kvE6tile;\n\tcvta.shared.u64 %rd2, %rd1;\n"
                "\tst.global.b64 [%rd3], %rd2;\n}\n",
            "the converted null read through":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tld.shared.b32 %r1, [%rd131];\n}\n",
            "a generic address converted to a shared one":
                ".visible .entry k()\n{\n\tcvta.to.shared.u64 %rd131, %rd9;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n"
                "\tsetp.ne.b64 %p8, %rd132, %rd131;\n}\n",
            "the converted null compared by order":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tmov.b64 %rd132, _ZZ1kvE6tile;\n\tsetp.lt.u64 %p8, %rd132, %rd131;\n}\n",
            "the converted null compared with a computed value":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tadd.s64 %rd132, %rd9, 8;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n}\n",
            "the converted null also stored":
                self.SHARED_NULL_TEST.replace("\tret;", "\tst.global.b64 [%rd4], %rd131;\n\tret;"),
            "a harmless kernel does not clear the next one":
                self.SHARED_NULL_TEST + ".visible .entry m()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tst.global.b64 [%rd4], %rd131;\n}\n",
            "the address register also stored":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n"
                "\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tst.global.b64 [%rd4], %rd132;\n\tret;\n}\n",
            "the address register defined again before the test":
                ".visible .entry k()\n{\n\tmov.b64 %rd132, 0xffffffffffffffff;\n\tmov.b64 %rd130, 0;\n"
                "\tcvta.to.shared.u64 %rd131, %rd130;\n\tsetp.eq.b64 %p8, %rd132, %rd131;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n\tret;\n}\n",
            "the address register defined after the test":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n"
                "\tsetp.eq.b64 %p8, %rd132, %rd131;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n\tret;\n}\n",
            "the null defined again":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n\tmov.b64 %rd130, %rd9;\n"
                "\tmov.b64 %rd132, _ZZ1kvE6tile;\n\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tret;\n}\n",
            "a derived shared address stored":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n"
                "\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tadd.s64 %rd9, %rd132, 16;\n\tst.global.b64 [%rd4], %rd9;\n\tret;\n}\n",
            "a derived shared address used by a generic access":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n"
                "\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tadd.s64 %rd9, %rd132, 16;\n\tld.b32 %r1, [%rd9];\n\tret;\n}\n",
            "a derived shared address stored as the value of a shared store":
                ".visible .entry k()\n{\n\tmov.b64 %rd130, 0;\n\tcvta.to.shared.u64 %rd131, %rd130;\n\tmov.b64 %rd132, _ZZ1kvE6tile;\n"
                "\tsetp.ne.b64 %p8, %rd132, %rd131;\n\tst.shared.b64 [%rd3], %rd132;\n\tret;\n}\n",
            "a local address": ".visible .entry k()\n{\n\tcvta.to.local.u64 %rd1, %rd2;\n}\n",
        }
        for name, text in refused.items():
            with self.subTest(name):
                with self.assertRaisesRegex(ValueError, "mixed address spaces"):
                    scalarize(text)

    # The capabilities of a build: a cubin for each --cuda-gpu-arch and the PTX of one of them.
    def test_targets(self):
        flags = ["-O2", "--cuda-gpu-arch=sm_75", "--cuda-gpu-arch=sm_86", "--cuda-gpu-arch=sm_120",
                 "--cuda-gpu-arch=sm_121", "--cuda-include-ptx=sm_75", "-Wall"]
        rest, cubins, ptx = split_targets(flags)
        self.assertEqual(rest, ["-O2", "-Wall"])
        self.assertEqual(cubins, ["75", "86", "120", "121"])
        self.assertEqual(ptx, "75")
        self.assertEqual(split_targets(["--cuda-gpu-arch=sm_100a"])[1:], (["100a"], None))

    def test_targets_refused(self):
        refused = {
            "no capability": ["-O2"],
            "a capability twice": ["--cuda-gpu-arch=sm_86", "--cuda-gpu-arch=sm_86"],
            "PTX with no cubin of it (clang would leave the PTX out)":
                ["--cuda-gpu-arch=sm_86", "--cuda-include-ptx=sm_75"],
            "two PTX": ["--cuda-gpu-arch=sm_75", "--cuda-gpu-arch=sm_86", "--cuda-include-ptx=sm_75",
                        "--cuda-include-ptx=sm_86"],
        }
        for name, flags in refused.items():
            with self.subTest(name):
                with self.assertRaises(ValueError):
                    split_targets(flags)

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
