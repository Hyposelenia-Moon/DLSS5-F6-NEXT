# SPDX-License-Identifier: GPL-3.0-or-later
"""Evaluate matched F6 overlay samples. All durations are in milliseconds."""
from collections import Counter, defaultdict
from math import isfinite

import numpy as np


MODES = ('ref_off', 'ref_hdr', 'f6_off', 'f6_hdr', 'f6_nr')
TIMES = ('frame_ms', 'avg_frame_ms', 'dlss_sr_gpu_ms', 'reflex_ms', 'pre_gpu_ms',
         'simulation_ms', 'queue_ms', 'present_ms', 'driver_ms', 'gpu_render_ms',
         'gpu_active_ms', 'sr_gpu_ms', 'nr_gpu_ms', 'nr_reconstruction_ms',
         'cpu_render_ms', 'mod_gpu_ms', 'input_display_ms')
FPS = ('output_fps', 'base_fps')
TEXT = ('api_precision_mode', 'reshade_before_sr', 'source_cpu_table', 'other_fields')
KEY = ('group', 'mode', 'run')
SAMPLES = KEY + ('elapsed_s',) + FPS + TIMES + TEXT
NA = ('未显示', '未执行')
CORE = {'frame_ms', 'gpu_render_ms', 'gpu_active_ms', 'pre_gpu_ms', 'queue_ms', 'present_ms'}


def number(value, key):
    x = float(value)
    if not isfinite(x) or x < 0 or (key in FPS and x == 0):
        raise ValueError(f'{key} 数值无效')
    return x


def key_for(row):
    return tuple(row[k] for k in KEY)


def group_samples(rows):
    groups = defaultdict(list)
    for row in rows:
        groups[key_for(row)].append(row)
    return groups


def validate_run(rows):
    """Keep missing readings explicit. Never substitute zero for an omitted field."""
    if not rows:
        raise ValueError('无采样')
    metrics = [k for k in rows[0] if k in FPS or k.endswith('_ms')]
    times = []
    values = {k: [] for k in metrics}
    status = {k: Counter() for k in TEXT}
    for row in rows:
        if any(not row[k] for k in SAMPLES) or any(not row[k] for k in metrics):
            raise ValueError('字段为空，未显示或未执行的字段须明确注明')
        times.append(number(row['elapsed_s'], 'elapsed_s'))
        for k in metrics:
            v = row[k]
            values[k].append(v if v in NA else number(v, k))
        for k in TEXT:
            status[k][row[k]] += 1
    if times[-1] - times[0] < 30 or any(b <= a for a, b in zip(times, times[1:])):
        raise ValueError('需要至少 30 秒的单调递增采样时间')
    if any(v in NA for v in values['output_fps']):
        raise ValueError('缺少输出帧率')
    return values, {'duration_s': times[-1] - times[0], 'count': len(times),
                    'max_gap_s': max(np.diff(times).tolist()), 'text': status}


def summary(values):
    result = {}
    for field, readings in values.items():
        data = [x for x in readings if x not in NA]
        stats = {'n': len(data), **{why: readings.count(why) for why in NA}}
        if data:
            median, p95 = np.percentile(data, [50, 95], method='linear')
            stats.update(median=float(median), p95=float(p95))
        result[field] = stats
    return result


def evaluate(modes, cap):
    """Use F6-off only when a matching original overlay stage was not available."""
    missing = []
    tests = {}

    def test(name, observed, limit, source, minimum=False):
        tests[name] = {'value': observed, 'source': source, 'min' if minimum else 'max': limit,
                       'within_limits': observed >= limit if minimum else observed <= limit}

    r0, r1, t0, t1 = [modes[m]['output_fps']['median'] for m in MODES[:4]]
    test('fps_delta', t0 - t1, r0 - r1 + max(.01 * r0, 2), 'ref_off - ref_hdr')
    test('fps_floor', t1, .99 * r1, 'ref_hdr', minimum=True)
    for field, current in modes['f6_hdr'].items():
        if field in FPS:
            continue
        if not current['n']:
            if field in CORE or modes['ref_hdr'][field]['n']:
                missing.append('f6_hdr.' + field)
            continue
        source = 'ref_hdr' if modes['ref_hdr'][field]['n'] else 'f6_off'
        control = modes[source][field]
        if not control['n']:
            missing.append('control.' + field)
            continue
        for stat, factor, floor in [('median', .05, .5), ('p95', .10, 1.)]:
            base = control[stat]
            extra = max(factor * base, floor)
            if field in ('reflex_ms', 'input_display_ms'):
                extra = min(extra, 1. if stat == 'median' else .05 * base)
            test(field + '.' + stat, current[stat], base + extra, source)
    if not any(modes['f6_hdr'][k]['n'] and modes['ref_hdr'][k]['n']
               for k in ('reflex_ms', 'input_display_ms')):
        missing.append('原参考与重做缺少同口径的 Reflex 或输入到显示延迟')
    if not any(modes['f6_nr'][k]['n'] for k in ('nr_gpu_ms', 'nr_reconstruction_ms')):
        missing.append('NR 开启组未记录 NR GPU 或 NR 重构 GPU')
    for m, stats in modes.items():
        if m.startswith('f6') and not stats['base_fps']['n']:
            missing.append(m + '.base_fps')
        for field, s in stats.items():
            if s['n'] and (s['未显示'] or s['未执行']):
                missing.append(f'{m}.{field} 采样中断')
    return {'comparisons': tests, 'missing': missing, 'd_ref': r0 - r1, 'd_new': t0 - t1,
            'cap_bound': bool(cap and min(r0, r1, t0, t1) >= .99 * cap),
            'within_limits': not missing and all(t['within_limits'] for t in tests.values())}
