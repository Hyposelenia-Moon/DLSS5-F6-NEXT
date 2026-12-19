# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic unit fixtures only. These runs are not game captures."""
from collections import Counter
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np

import audit
import matrix
import performance as perf
import pq


class InFolder(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.ref = self.root / 'ref.raw'
        self.new = self.root / 'new.raw'
        self.image = self.root / 'heat.png'


class Colour(InFolder):
    def test_ciede2000(self):
        # Published Sharma, Wu & Dalal supplementary test data, pairs 1, 2,
        # 7, 9, 11 and 34. Includes neutral and opposite hue boundaries.
        examples = [
            ((50, 2.6772, -79.7751), (50, 0., -82.7485), 2.0425),
            ((50, 3.1571, -77.2803), (50, 0., -82.7485), 2.8615),
            ((50, 0., 0.), (50, -1., 2.), 2.3669),
            ((50, 2.49, -.001), (50, -2.49, .0009), 7.1792),
            ((50, 2.49, -.001), (50, -2.49, .0011), 7.2195),
            ((2.0776, .0795, -1.135), (.9033, -.0636, -.5514), .9082)]
        first, second, expected = (np.array(x).T for x in zip(*examples))
        for a, b in [(first, second), (second, first)]:
            np.testing.assert_allclose(pq.delta_e00(a, b), expected, atol=.00005)

    def test_transfer_and_d65(self):
        np.testing.assert_allclose(pq.NITS[[0, 1023]], [0, 10000])
        np.testing.assert_allclose(pq.eotf(np.array([.5080784215, .7518270962]) * 1023),
                                   [100, 1000], atol=.00001)
        lab = pq.lab(np.array([[1023, 1023, 1023], [0, 0, 0]]), 10000)
        np.testing.assert_allclose(lab, [[100, 0], [0, 0], [0, 0]], atol=1e-8)
        np.testing.assert_equal(pq.unpack(np.array([(3 << 30) + (8 << 20) + (2 << 10) + 9], '<u4')),
                                [[9, 2, 8]])

    def test_one_bad_frame_cannot_be_averaged_away(self):
        original = np.full((5, 65537), 0xc0000000, dtype='<u4')
        trial = np.zeros_like(original)
        trial[4, -1] = 1023 << 20
        original.tofile(self.ref)
        trial.tofile(self.new)
        result = pq.compare(self.ref, self.new, 65537, 1, 203, self.image)
        self.assertFalse(result['within_limits'])
        self.assertTrue(all(f['within_limits'] for f in result['frames'][:4]))
        self.assertEqual(result['frames'][-1]['max_rgb_lsb'], [0, 0, 1023])
        self.assertTrue(self.image.read_bytes().startswith(b'\x89PNG'))

    def test_fraction_threshold_and_rgb_joint_mask(self):
        a = np.zeros(100, dtype='<u4')
        b = a.copy()
        b[1] = 2
        heat = np.zeros(100, dtype=np.uint8)
        boundary = pq.frame_stats(a, b, 203., heat)
        self.assertEqual(boundary['all_rgb_le_1_lsb_fraction'], .99)
        self.assertTrue(boundary['within_limits'])
        b[0] = 2 << 10
        self.assertFalse(pq.frame_stats(a, b, 203., heat)['within_limits'])

    def test_missing_misaligned_short_or_self_reference(self):
        for size in [4 * 4, 5 * 4 + 1]:
            self.ref.write_bytes(bytes(size))
            self.new.write_bytes(bytes(size))
            with self.assertRaises(ValueError):
                pq.compare(self.ref, self.new, 1, 1, 203, self.image)
        with self.assertRaises(ValueError):
            pq.compare(self.ref, self.ref, 1, 1, 203, self.image)
        self.ref.write_bytes(bytes(20))
        self.new.write_bytes(bytes(24))
        with self.assertRaises(ValueError):
            pq.compare(self.ref, self.new, 1, 1, 203, self.image)


def overlay(count=31):
    return [dict(dict.fromkeys(perf.SAMPLES, '10'), elapsed_s=str(t), output_fps='220',
                 base_fps='55', gpu_render_ms=str(t), input_display_ms='未显示',
                 mod_gpu_ms='未执行') for t in range(count)]


def performance_fixture():
    values, _ = perf.validate_run(overlay())
    return {mode: perf.summary(values) for mode in perf.MODES}


class Sampling(InFolder):
    def test_stats_zero_missing_and_negative(self):
        values, detail = perf.validate_run(overlay())
        stats = perf.summary(values)
        self.assertEqual(detail['duration_s'], 30)
        self.assertEqual(stats['gpu_render_ms']['median'], 15)
        self.assertEqual(stats['gpu_render_ms']['p95'], 28.5)
        self.assertEqual(stats['mod_gpu_ms']['未执行'], 31)
        self.assertNotIn('median', stats['mod_gpu_ms'])
        for v in ('nan', '-1', 'Infinity', ''):
            rows = overlay()
            rows[-1]['gpu_render_ms'] = v
            with self.assertRaises(ValueError):
                perf.validate_run(rows)
        with self.assertRaises(ValueError):
            perf.validate_run(overlay(30))

    def test_tolerances_control_and_latency(self):
        data = performance_fixture()
        data['ref_hdr']['queue_ms'] = {'n': 0}
        data['f6_hdr']['queue_ms']['median'] = 10.5
        result = perf.evaluate(data, 220)
        self.assertTrue(result['within_limits'])
        self.assertTrue(result['cap_bound'])
        self.assertEqual(result['comparisons']['queue_ms.median']['source'], 'f6_off')
        data['f6_hdr']['reflex_ms']['p95'] = 10.51
        data['f6_hdr']['gpu_render_ms']['median'] = 15.76
        data['f6_hdr']['frame_ms']['p95'] = 11.01
        tests = perf.evaluate(data, 0)['comparisons']
        for metric in ('reflex_ms.p95', 'gpu_render_ms.median', 'frame_ms.p95'):
            self.assertFalse(tests[metric]['within_limits'])

    def test_fps_floor_independent_from_extra_cost(self):
        data = performance_fixture()
        data['f6_hdr']['output_fps']['median'] = 217.
        data['f6_off']['output_fps']['median'] = 217.
        metrics = perf.evaluate(data, 240)['comparisons']
        self.assertTrue(metrics['fps_delta']['within_limits'])
        self.assertFalse(metrics['fps_floor']['within_limits'])
        data['f6_hdr']['output_fps']['median'] = 220.
        data['f6_off']['output_fps']['median'] = 223.
        metrics = perf.evaluate(data, 0)['comparisons']
        self.assertFalse(metrics['fps_delta']['within_limits'])
        self.assertTrue(metrics['fps_floor']['within_limits'])

    def test_capped_controls_and_insufficient_repetitions(self):
        files = ['proof.dat'] * 6
        (self.root / 'proof.dat').write_bytes(b'test fixture')
        runs, samples = [], []
        for mode in perf.MODES:
            for i in range(3):
                runs.append(['primary', mode, i, 220, *files])
                for row in overlay():
                    row.update(group='primary', mode=mode, run=i)
                    samples.append([row[k] for k in perf.SAMPLES])
        matrix.write_csv(self.root / 'samples.csv', perf.SAMPLES, samples)
        matrix.write_csv(self.root / 'runs.csv', matrix.RUN_COLUMNS, runs)
        job = audit.Audit(self.root, self.root)
        job.performance({'sample_interval_s': 1})
        self.assertIn('主组接近上限', ' '.join(job.missing))
        self.assertEqual(len(job.report['runs']), 15)
        (self.root / 'runs.csv').unlink()
        matrix.write_csv(self.root / 'runs.csv', matrix.RUN_COLUMNS, runs[:-1])
        job = audit.Audit(self.root, self.root)
        job.performance({'sample_interval_s': 1})
        self.assertIn('缺少三次有效测量', ' '.join(job.missing))


class Coverage(InFolder):
    def test_reference_matrix(self):
        self.assertEqual(Counter(k['group'] for k in matrix.KEYS), {'base': 3, 'visible': 26, 'filmic': 17})
        self.assertEqual(len(matrix.DEFAULTS), 46)
        self.assertEqual(matrix.DEFAULTS['ToneMapUINits'], '400')
        self.assertEqual(matrix.DEFAULTS['GammaCorrection'], '1')
        rows = list(matrix.plan())
        self.assertEqual(len(rows), len(set(case for case, _, _ in rows)))
        for case, _, changes in rows:
            settings = audit.expected_values(changes)
            if case.startswith('SDRFilmic'):
                self.assertEqual(settings['ToneMapType'], '2')
            if case.startswith('mix_'):
                self.assertGreaterEqual(sum(settings[k] != v for k, v in matrix.DEFAULTS.items()), 3)
        self.assertGreaterEqual(len(matrix.COMBOS), 12)

    def test_ini_preset_and_mapping(self):
        base = [k['key'] for k in matrix.KEYS if k['group'] == 'base']
        data = [f'[{audit.SECTION}]'] + [f'{k}={matrix.DEFAULTS[k]}' for k in base]
        data += [f'[{audit.SECTION}-preset2]']
        data += [f'{k}={v}' for k, v in matrix.DEFAULTS.items() if k not in base]
        cfg = self.root / 'test.ini'
        cfg.write_text('\n'.join(data), encoding='utf-8')
        audit.compare_ini(cfg, '2', matrix.DEFAULTS)
        with self.assertRaises(ValueError):
            audit.compare_ini(cfg, '2', matrix.DEFAULTS, trial=True)
        cfg.write_text('[F6HDR]\nPreset=2\nEnabled=1\n' + '\n'.join(data), encoding='utf-8')
        audit.compare_ini(cfg, '2', matrix.DEFAULTS, trial=True)
        with self.assertRaises(ValueError):
            audit.compare_ini(cfg, '1', matrix.DEFAULTS)
        with self.assertRaises(ValueError):
            audit.compare_ini(cfg, '2', audit.expected_values('SceneGammaCorrection=2.2'))

    def test_blank_template_is_incomplete(self):
        matrix.init(self.root / 'data')
        job = audit.Audit(self.root / 'data', self.root)
        job.run(None)
        self.assertEqual(job.finish(), 2)
        report = json.loads((self.root / 'report.json').read_text(encoding='utf-8'))
        self.assertFalse(report['cases'])
        self.assertFalse(report['groups'])
        self.assertIn('reported_failure', '\n'.join(report['missing']))
        problems = '\n'.join(report['missing'])
        for key in ('launcher_import', 'launcher_restart', 'launcher_binding', 'launcher_rollback',
                    'native_pq', 'pr_commit', 'author', 'acceptance'):
            self.assertIn(key, problems)
        folder = self.root / 'data'
        self.assertEqual(len(list(audit.read_csv(folder / 'frames.csv', matrix.FRAME_COLUMNS))), 151)
        self.assertEqual(len(list(audit.read_csv(folder / 'runs.csv', matrix.RUN_COLUMNS))), 30)

    def test_release_identity_and_launcher_exception(self):
        package = self.root / 'fixture.zip'
        package.write_bytes(b'test package')
        log = self.root / 'launcher.log'
        log.write_text('fixture', encoding='utf-8')
        env = dict(game_hdr='on', native_signal='R10G10B10A2/PQ/BT.2020',
                   pr_url='https://github.com/Hyposelenia-Moon/DLSS5-F6-NEXT/pull/1',
                   pr_commit='a' * 40, build_commit='a' * 40, package=package.name,
                   package_sha256=audit.sha(package), launcher_log=log.name, launcher_slot='F6-HDR-20261219')
        job = audit.Audit(self.root, self.root)
        job.delivery(env)
        self.assertFalse(job.missing or job.failed)
        log.write_text('System.NullReferenceException', encoding='utf-8')
        job = audit.Audit(self.root, self.root)
        job.delivery(dict(env, build_commit='b' * 40, package_sha256='f' * 64, game_hdr='off',
                          launcher_slot='old', pr_url='https://github.com/user/repo/pull/1'))
        self.assertEqual(len(job.failed), 3)
        self.assertEqual(len(job.missing), 3)
        self.assertEqual(job.finish(), 1)

    def test_independent_signoff(self):
        env = dict(pr_commit='a' * 40, package_sha256='b' * 64)
        rows = []
        for i, role in enumerate(matrix.ROLES):
            for ext in ('report', 'sig'):
                (self.root / f'{role}.{ext}').write_text('fixture ' + role, encoding='utf-8')
            rows.append([role, role, '2026-12-19', 101 + i, env['pr_commit'], env['package_sha256'],
                         role + '.report', role + '.sig', 'ok'])
        matrix.write_csv(self.root / 'signoff.csv', matrix.SIGNOFF_COLUMNS, rows)
        job = audit.Audit(self.root, self.root)
        job.signoff(env)
        self.assertFalse(job.missing or job.failed)
        (self.root / 'signoff.csv').unlink()
        rows[1][1] = rows[0][1]
        rows[1][3] = 0
        rows[1][4] = 'f' * 40
        rows[1][-2] = rows[0][-2]
        matrix.write_csv(self.root / 'signoff.csv', matrix.SIGNOFF_COLUMNS, rows)
        job.signoff(env)
        self.assertEqual(len(job.failed), 1)
        self.assertEqual(len(job.missing), 2)
        for bad in ('', '-1', '0', '4294967296', '1.5', 'unknown'):
            self.assertFalse(audit.valid_pid(bad))


    def test_partial_frames_do_not_count_as_complete(self):
        matrix.init(self.root / 'data')
        folder = self.root / 'data'
        self.ref.write_bytes(bytes(20))
        self.new.write_bytes(bytes(16) + bytes([255, 3, 0, 0]))
        self.ref.rename(folder / 'a.raw')
        self.new.rename(folder / 'b.raw')
        cases = folder / 'frames.csv'
        rows = list(audit.read_csv(cases, matrix.FRAME_COLUMNS))
        rows[0].update(ref_raw='a.raw', f6_raw='b.raw')
        cases.unlink()
        matrix.write_csv(cases, matrix.FRAME_COLUMNS, (r.values() for r in rows))
        job = audit.Audit(folder, self.root)
        job.frames({'width': 1, 'height': 1, 'lab_white_nits': 203})
        self.assertTrue(job.missing)
        self.assertEqual(job.failed, ['baseline_highlights'])
        self.assertEqual(len(job.report['cases']), 1)
        self.assertIn('b.raw', job.hashes)


if __name__ == '__main__':
    unittest.main()
