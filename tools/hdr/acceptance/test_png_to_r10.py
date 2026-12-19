# SPDX-License-Identifier: GPL-3.0-or-later
"""Tiny generated PNG fixtures test unpacking only, never game equivalence."""
import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

import png_to_r10 as converter


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def png(samples=(64, 128, 192), depth=16, cicp=b'\x09\x10\0\x01', extra=b''):
    width = len(samples) // 3
    header = struct.pack('>2I5B', width, 1, depth, 2, 0, 0, 0)
    raw = b'\0' + struct.pack('>' + ('H' if depth == 16 else 'B') * len(samples), *samples)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header)
            + (chunk(b'cICP', cicp) if cicp else b'') + extra
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


class PngConversion(unittest.TestCase):
    def test_packing_and_channel_order(self):
        # Independent 10-bit input values 0, 15, 1023; 1, 512, 2.
        expected = struct.pack('<II', 0xfff03c00, 0xc0280001)
        for packing, words in [
            ('lsb10', (0, 15, 1023, 1, 512, 2)),
            ('msb10', (0, 960, 65472, 64, 32768, 128)),
            ('repeat10', (0, 960, 65535, 64, 32800, 128)),
            ('scaled10', (0, 961, 65535, 64, 32800, 128)),
        ]:
            self.assertEqual(converter.decode(png(words), packing), ((2, 1), expected))

    def test_reject_unlabelled_sdr_mixed_depth_crc_and_noninvertible(self):
        for bad in [png(cicp=None), png(cicp=bytes([1, 13, 0, 1])),
                    png(cicp=bytes([9, 16, 0, 0])), png(depth=8),
                    png(extra=chunk(b'sRGB', b'\0')), png()[:-1] + b'\0',
                    png((0, 1, 65535))]:
            with self.assertRaises(ValueError):
                converter.decode(bad, 'msb10')
        with self.assertRaises(ValueError):
            converter.decode(png((1024, 1, 0)), 'lsb10')
        with self.assertRaises(ValueError):
            converter.decode(png((960, 0, 0)), 'scaled10')

    def test_order_hashes_and_rejection_without_partial_output(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / 'target'
            paths = [Path(folder) / f'frame-{i}.png' for i in range(5)]
            for i, path in enumerate(paths):
                path.write_bytes(png((i, 0, 0)))
            with self.assertRaises(ValueError):
                converter.convert(paths[:4], out, 'lsb10')
            with self.assertRaises(ValueError):
                converter.convert([paths[0]] * 5, out, 'lsb10')
            converter.convert(paths, out, 'lsb10')
            raw = (out / 'frames.raw').read_bytes()
            self.assertEqual(struct.unpack('<5I', raw), tuple(0xc0000000 + i for i in range(5)))
            report = json.loads((out / 'conversion.json').read_text(encoding='utf-8'))
            self.assertEqual(report['raw_sha256'], hashlib.sha256(raw).hexdigest())
            self.assertEqual(report['frames'][2]['sha256'], hashlib.sha256(paths[2].read_bytes()).hexdigest())
            with self.assertRaises(ValueError):
                converter.convert(paths, out, 'lsb10')
            other = Path(folder) / 'mismatch'
            paths[1].write_bytes(png((0, 0, 0, 0, 0, 0)))
            with self.assertRaises(ValueError):
                converter.convert(paths, other, 'lsb10')
            self.assertFalse(other.exists())


if __name__ == '__main__':
    unittest.main()
