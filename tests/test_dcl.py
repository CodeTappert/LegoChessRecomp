import unittest

from legochess_setup.dcl import explode


class DclTests(unittest.TestCase):
    def test_blast_reference_vector(self):
        self.assertEqual(
            explode(bytes([0x00, 0x04, 0x82, 0x24, 0x25, 0x8F, 0x80, 0x7F])),
            b"AIAIAIAIAIAIA",
        )

    def test_truncated_stream_is_rejected(self):
        with self.assertRaises(ValueError):
            explode(b"")

    def test_bad_bitsize_is_rejected(self):
        with self.assertRaises(ValueError):
            explode(b"\x00\x00\x00")


if __name__ == "__main__":
    unittest.main()
