# SPDX-License-Identifier: GPL-3.0-or-later
"""Losslessly unpack original full-range RGB10 PQ samples from RGB16 PNG captures."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

import numpy as np


PACKINGS = ('msb10', 'lsb10', 'scaled10', 'repeat10')
PQ_BT2020 = bytes([9, 16, 0, 1])


def inspect_png(data):
    if not data.startswith(b'\x89PNG\r\n\x1a\n'):
        raise ValueError('PNG 签名无效')
    pos, size, pq, pixels = 8, None, False, False
    while pos + 12 <= len(data):
        n, name = struct.unpack_from('>I4s', data, pos)
        end = pos + 8 + n
        if end + 4 > len(data) or zlib.crc32(memoryview(data)[pos + 4:end]) != struct.unpack_from('>I', data, end)[0]:
            raise ValueError('PNG 块长度或校验错误')
        body = memoryview(data)[pos + 8:end]
        if name == b'IHDR':
            if pos != 8 or n != 13 or body[8:10] != bytes([16, 2]):
                raise ValueError('仅接收 16 位 RGB 真彩色 PNG，不允许 8 位或 Alpha')
            size = struct.unpack_from('>II', body)
        elif not size:
            raise ValueError('缺少 PNG 文件头')
        elif name == b'cICP':
            if pq or pixels or body != PQ_BT2020:
                raise ValueError('cICP 必须是 BT.2020 / PQ / RGB / 全范围 (9,16,0,1)')
            pq = True
        elif name in (b'sRGB', b'gAMA', b'iCCP', b'tRNS', b'acTL', b'fcTL', b'fdAT'):
            raise ValueError(f'不支持混合色彩标记、透明或动画块 {name!r}')
        elif name == b'cHRM' and body != struct.pack('>8I', 31270, 32900, 70800, 29200, 17000, 79700, 13100, 4600):
            raise ValueError('cHRM 与 BT.2020 色度不一致')
        elif name == b'IDAT':
            pixels = True
        elif name == b'IEND':
            if n == 0 and end + 4 == len(data) and pq and pixels and min(size) > 0:
                return size
            break
        pos = end + 4
    raise ValueError('缺少明确的 PQ 色彩标记或 PNG 不完整')


def decode(data, packing):
    w, h = inspect_png(data)
    # Disable format negotiation, rotation and frame synthesis. FFmpeg must
    # provide the decoder's original big-endian RGB48 samples directly.
    result = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-xerror', '-noautorotate',
                             '-f', 'image2pipe', '-c:v', 'png', '-i', 'pipe:0', '-frames:v', '1',
                             '-pix_fmt', '+rgb48be', '-f', 'rawvideo', 'pipe:1'],
                            input=data, stdout=subprocess.PIPE, check=True)
    if len(result.stdout) != w * h * 6:
        raise ValueError('RGB16 解码长度错误')
    r, g, b = np.frombuffer(result.stdout, '>u2').reshape(-1, 3).T
    packed = np.full(w * h, 3 << 30, dtype='<u4')
    for shift, samples in zip((0, 10, 20), (r, g, b)):
        codes = samples.astype(np.uint32)
        if packing == 'lsb10':
            valid = codes.max() <= 1023
        else:
            codes >>= 6
            if packing == 'msb10':
                encoded = codes << 6
            elif packing == 'scaled10':
                encoded = (codes * 65535 + 511) // 1023
            elif packing == 'repeat10':
                encoded = (codes << 6) | (codes >> 4)
            else:
                raise ValueError('未指定有效的打包方式')
            valid = np.array_equal(encoded, samples)
        if not valid:
            raise ValueError('像素不能按指定方式无损还原为 10 位，停止转换')
        packed |= codes << shift
    return (w, h), packed.tobytes()


def convert(paths, out, packing):
    if len(paths) < 5 or len({p.resolve() for p in paths}) != len(paths):
        raise ValueError('按时间顺序输入至少 5 个独立文件')
    if out.exists():
        raise ValueError('请指定尚不存在的输出目录')
    size = None
    records = []
    digest = hashlib.sha256()
    version = subprocess.check_output(['ffmpeg', '-version'], text=True).splitlines()[0]
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        staged = Path(tmp) / 'result'
        staged.mkdir()
        with (staged / 'frames.raw').open('xb') as stream:
            for path in paths:
                data = path.read_bytes()
                try:
                    dimensions, frame = decode(data, packing)
                except ValueError as error:
                    raise ValueError(f'{path.name} {error}') from error
                if size and dimensions != size:
                    raise ValueError('不同帧分辨率不一致')
                size = dimensions
                stream.write(frame)
                digest.update(frame)
                records.append(dict(name=path.name, sha256=hashlib.sha256(data).hexdigest()))
        info = dict(packing=packing, cicp=list(PQ_BT2020), width=size[0], height=size[1],
                    ffmpeg=version, frames=records, raw_sha256=digest.hexdigest())
        (staged / 'conversion.json').write_text(json.dumps(info, indent=2, ensure_ascii=False), encoding='utf-8')
        staged.rename(out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--packing', required=True, choices=PACKINGS)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('frames', type=Path, nargs='+')
    args = parser.parse_args()
    try:
        convert(args.frames, args.out, args.packing)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
