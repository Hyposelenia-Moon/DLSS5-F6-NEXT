# SPDX-License-Identifier: GPL-3.0-or-later
"""Full-range R10G10B10A2 PQ/BT.2020 only. Never apply an SDR tone curve."""
import struct
import zlib

import numpy as np


def eotf(codes):
    """SMPTE ST 2084 inverse transfer, 10-bit codes to cd/m²."""
    p = (codes / 1023.0) ** (32 / 2523)
    return 10000 * (np.maximum(p - 3424 / 4096, 0) /
                    (2413 / 128 - 2392 / 128 * p)) ** (16384 / 2610)


NITS = eotf(np.arange(1024, dtype=np.float64))
RGB_XYZ = np.array([[.636958048301, .144616903586, .168880975164],
                    [.262700212011, .677998071519, .059301716470],
                    [0., .028072693049, 1.060985057711]])
D65 = RGB_XYZ.sum(axis=1)


def lab(rgb, white):
    # One fixed D65 white for both sources, including values above paper white.
    xyz = NITS[rgb] @ RGB_XYZ.T / (D65 * white)
    delta = 6 / 29
    x, y, z = np.where(xyz > delta ** 3, np.cbrt(xyz), xyz / (3 * delta**2) + 4 / 29).T
    return 116 * y - 16, 500 * (x - y), 200 * (y - z)


def delta_e00(first, second):
    """CIEDE2000, kL=kC=kH=1. Hue branches are in degrees."""
    l1, a1, b1 = first
    l2, a2, b2 = second

    def weight(c):
        c7 = c ** 7
        return np.sqrt(c7 / (c7 + 25**7))

    factor = 1.5 - .5 * weight((np.hypot(a1, b1) + np.hypot(a2, b2)) / 2)
    a1, a2 = factor * a1, factor * a2
    c1, c2 = np.hypot(a1, b1), np.hypot(a2, b2)
    h1, h2 = np.degrees(np.arctan2(b1, a1)) % 360, np.degrees(np.arctan2(b2, a2)) % 360
    neutral = (c1 * c2 == 0)
    dh = h2 - h1
    wrap = np.abs(dh) > 180
    dh = np.where(neutral, 0, np.where(wrap, dh - np.sign(dh) * 360, dh))
    hs = h1 + h2
    h = np.where(neutral, hs, (hs + np.where(wrap, np.where(hs < 360, 360, -360), 0)) / 2)
    c = (c1 + c2) / 2
    t = (1 - .17 * np.cos(np.radians(h - 30)) + .24 * np.cos(np.radians(2 * h))
         + .32 * np.cos(np.radians(3 * h + 6)) - .20 * np.cos(np.radians(4 * h - 63)))
    ll = ((l1 + l2) / 2 - 50) ** 2
    dl = (l2 - l1) / (1 + .015 * ll / np.sqrt(20 + ll))
    dc = (c2 - c1) / (1 + .045 * c)
    d_h = 2 * np.sqrt(c1 * c2) * np.sin(np.radians(dh / 2)) / (1 + .015 * c * t)
    rt = -2 * weight(c) * np.sin(np.radians(60 * np.exp(-((h - 275) / 25)**2)))
    return np.sqrt(dl**2 + dc**2 + d_h**2 + rt * dc * d_h)


def unpack(words):
    return ((words[:, None] >> np.array([0, 10, 20], dtype=np.uint32)) & 1023).astype(np.int16)


def frame_stats(reference, trial, white, heat):
    total = peak = 0.
    over = bad = changed = 0
    max_codes = np.zeros(3, dtype=np.int16)
    # Limit the double precision working set, including at 4K and above.
    for start in range(0, reference.size, 65536):
        block = slice(start, start + 65536)
        r, t = reference[block], trial[block]
        mask = ((r ^ t) & 0x3fffffff) != 0
        if not mask.any():
            continue
        a, b = unpack(r[mask]), unpack(t[mask])
        diff = np.abs(a - b)
        max_codes = np.maximum(max_codes, diff.max(axis=0))
        bad += int(np.count_nonzero((diff > 1).any(axis=1)))
        de = delta_e00(lab(a, white), lab(b, white))
        total += float(de.sum())
        peak = max(peak, float(de.max()))
        over += int(np.count_nonzero(de > 1))
        changed += len(de)
        heat[block][mask] = np.maximum(heat[block][mask], np.minimum(255, np.rint(de * 102)))
    n = reference.size
    return dict(pixels=n, changed=changed, mean_de00=total / n, max_de00=peak,
                de00_le_1_fraction=(n - over) / n, all_rgb_le_1_lsb_fraction=(n - bad) / n,
                max_rgb_lsb=max_codes.tolist(),
                within_limits=total <= .5 * n and peak <= 2.5 and 100 * max(over, bad) <= n)


def save_gray_png(path, data):
    """Lossless diagnostic image, black = 0, white = at least 2.5 ΔE."""
    def chunk(name, payload):
        return (struct.pack('>I', len(payload)) + name + payload
                + struct.pack('>I', zlib.crc32(name + payload)))
    h, w = data.shape
    raw = b''.join(b'\0' + row.tobytes() for row in data)
    path.write_bytes(b'\x89PNG\r\n\x1a\n'
                     + chunk(b'IHDR', struct.pack('>2I5B', w, h, 8, 0, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def compare(reference, trial, width, height, white, image):
    if reference.samefile(trial):
        raise ValueError('同一文件不能同时作为原始参考与重做录制')
    size = reference.stat().st_size
    count, remainder = divmod(size, 4 * width * height)
    if remainder or count < 5 or size != trial.stat().st_size:
        raise ValueError('两边应有相同数量的完整 R10 帧，至少 5 帧')
    heat = np.zeros(width * height, dtype=np.uint8)
    arrays = [np.memmap(path, dtype='<u4', mode='r', shape=(count, width * height))
              for path in (reference, trial)]
    frames = [frame_stats(a, b, white, heat) for a, b in zip(*arrays)]
    save_gray_png(image, heat.reshape(height, width))
    return dict(frames=frames, heatmap=image.name, all_rgb_identical=not any(f['changed'] for f in frames),
                within_limits=all(f['within_limits'] for f in frames))
