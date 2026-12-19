# SPDX-License-Identifier: GPL-3.0-or-later
"""Run local evidence checks. No game control, synthetic references or network access."""
import argparse
import configparser
import csv
import hashlib
import json
import re
from datetime import date
from math import isfinite
from collections import defaultdict
from pathlib import Path

import matrix
import performance as perf
import pq

ADDON_HASH = 'ed918803051ea246cca8c693eeb6bf427b72dda974475f54504e4bee2f9f1c23'
SECTION = 'genshin-native-lut-hdr-v4'
ERRORS = (OSError, UnicodeError, ValueError, csv.Error, configparser.Error)


def valid_pid(text):
    return bool(re.fullmatch(r'[1-9][0-9]{0,9}', text)) and int(text) <= 0xffffffff


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_csv(path, header):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        reader = csv.DictReader(stream)
        fields = reader.fieldnames or []
        if len(set(fields)) != len(fields) or not set(header) <= set(fields):
            raise ValueError(f'{path.name} 缺列或重复列')
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f'{path.name} 第 {reader.line_num} 行列数错误')
            yield {key: value.strip() for key, value in row.items()}


def expected_values(changes):
    values = matrix.DEFAULTS.copy()
    supplied = set()
    for pair in changes.split():
        key, value = pair.split('=', 1)
        if key not in values or key in supplied:
            raise ValueError(f'键名重复或未知 {key}')
        if key == 'uiLanguage':
            if value not in ('en-US', 'zh-CN'):
                raise ValueError('语言无效')
        else:
            perf.number(value, key)
        supplied.add(key)
        values[key] = value
    return values


def compare_ini(file, preset, expected, trial=False):
    parser = configparser.ConfigParser(interpolation=None, strict=True, inline_comment_prefixes=(';', '#'))
    parser.optionxform = str
    with file.open(encoding='utf-8-sig') as stream:
        parser.read_file(stream)
    if trial and (parser.get('F6HDR', 'Enabled', fallback=None) != '1' or
                  parser.get('F6HDR', 'Preset', fallback=None) != preset):
        raise ValueError('F6 开关或实际选中的预设不符')
    wrong = []
    for spec in matrix.KEYS:
        key = spec['key']
        section = SECTION if spec['group'] == 'base' else SECTION + '-preset' + preset
        actual = parser.get(section, key, fallback=None)
        if actual is None or (actual != expected[key] if key == 'uiLanguage'
                              else float(actual) != float(expected[key])):
            wrong.append(key)
    if wrong:
        raise ValueError(f'{file.name} 缺键或不符 ' + ', '.join(wrong))


class Audit:
    def __init__(self, root, out):
        self.root = root.resolve(strict=True)
        self.out = out
        self.hashes = {}
        self.missing = []
        self.failed = []
        self.notes = []
        self.report = dict(sha256=self.hashes, missing=self.missing, failed=self.failed, review=self.notes)

    def file(self, name):
        if not isinstance(name, str) or not name.strip():
            raise ValueError('缺少路径')
        target = (self.root / name).resolve(strict=True)
        if not target.is_relative_to(self.root) or not target.is_file() or not target.stat().st_size:
            raise ValueError(f'缺少目录内非空的证据文件 {name}')
        key = target.relative_to(self.root).as_posix()
        if key not in self.hashes:
            self.hashes[key] = sha(target)
        return target

    def run(self, addon):
        if addon is None or not addon.is_file() or addon.stat().st_size != 812032 or sha(addon) != ADDON_HASH:
            self.missing.append('未核实唯一参考 addon 的大小与 SHA-256')
        else:
            self.report['addon_sha256'] = ADDON_HASH
        env = json.loads(self.file('environment.json').read_text(encoding='utf-8-sig'))
        if not isinstance(env, dict):
            raise ValueError('environment.json 应是对象')
        self.report['environment'] = env
        for name in matrix.ENVIRONMENT:
            v = env.get(name)
            if (type(v) not in (int, float, str) or not str(v).strip()
                    or isinstance(v, float) and not isfinite(v)):
                self.missing.append('environment.' + name)
        if env.get('display_hdr') != 'on':
            self.missing.append('未确认桌面 HDR 开启')
        lut = str(env.get('lut_sha256', '')).lower()
        if len(lut) != 64 or any(c not in '0123456789abcdef' for c in lut):
            self.missing.append('未提供同一输出 LUT 的 SHA-256')
        for method in (self.delivery, self.frames, self.performance, self.manual, self.signoff):
            try:
                method(env)
            except ERRORS as exc:
                self.missing.append(f'{method.__name__} {exc}')

    def delivery(self, env):
        if env.get('game_hdr') != 'on' or env.get('native_signal') != 'R10G10B10A2/PQ/BT.2020':
            self.missing.append('未确认原生 HDR10 与 PQ/BT.2020 输出')
        if not re.fullmatch(r'https://github\.com/Hyposelenia-Moon/DLSS5-F6-NEXT/pull/[1-9][0-9]*/?',
                            str(env.get('pr_url', '')), flags=re.IGNORECASE):
            self.missing.append('缺少目标仓库正式 PR 链接')
        commit = str(env.get('pr_commit', ''))
        if not re.fullmatch('[0-9a-f]{40}', commit) or commit == '0' * 40:
            self.missing.append('PR commit 无效')
        elif commit != env.get('build_commit'):
            self.failed.append('PR 与构建提交不一致')
        if env.get('launcher_slot') != 'F6-HDR-20261219':
            self.missing.append('未确认 F6-HDR-20261219 绑定')
        for key in ('package', 'launcher_log'):
            try:
                path = self.file(env.get(key))
                if key == 'package':
                    digest = self.hashes[path.relative_to(self.root).as_posix()]
                    if digest != env.get('package_sha256'):
                        self.failed.append('覆盖包 SHA-256 不匹配')
                else:
                    with path.open(encoding='utf-8-sig') as stream:
                        if any('NullReferenceException' in line for line in stream):
                            self.failed.append('Launcher 日志包含 NullReferenceException')
            except ERRORS as exc:
                self.missing.append(f'{key} {exc}')

    def signoff(self, env):
        rows = list(read_csv(self.file('signoff.csv'), matrix.SIGNOFF_COLUMNS))
        if sorted(row['role'] for row in rows) != sorted(matrix.ROLES):
            raise ValueError('必须分别登记交付方自测、验收方独立复测')
        reviewers, signatures = set(), set()
        for row in rows:
            role = row['role']
            self.review(role, row['result'])
            if not row['reviewer'] or not valid_pid(row['pid']):
                self.missing.append(f'{role} 缺少签署人或有效游戏 PID')
            reviewers.add(row['reviewer'].casefold())
            if not row['commit'] or not row['package_sha256']:
                self.missing.append(f'{role} 缺少提交或包哈希')
            elif row['commit'] != env.get('pr_commit') or row['package_sha256'] != env.get('package_sha256'):
                self.failed.append(f'{role} 签署版本与送验版本不符')
            try:
                date.fromisoformat(row['date'])
                self.file(row['report'])
                signatures.add(self.file(row['signature']))
            except ERRORS as exc:
                self.missing.append(f'{role} 缺少日期、报告或签字记录 {exc}')
        if len(reviewers) != 2 or len(signatures) != 2:
            self.missing.append('需要两方独立签署记录')

    def frames(self, env):
        rows = list(read_csv(self.file('frames.csv'), matrix.FRAME_COLUMNS))
        tasks = {r['case']: r for r in rows}
        if len(tasks) != len(rows):
            raise ValueError('重复的画质用例')
        results = self.report['cases'] = {}
        used = set()
        for case, scene, changes in matrix.plan():
            row = tasks.get(case)
            if not row or not row['ref_raw'] or not row['f6_raw']:
                self.missing.append(f'{case} 缺少双侧 PQ 原始帧')
                continue
            try:
                if case != 'reported_failure' and (row['scene'] != scene or row['changes'] != changes):
                    raise ValueError('固定用例被更改')
                expected = expected_values(row['changes'])
                if case == 'reported_failure':
                    differences = (expected[k] != v if k == 'uiLanguage' else float(expected[k]) != float(v)
                                   for k, v in matrix.DEFAULTS.items())
                    if not row['scene'] or sum(differences) < 3:
                        raise ValueError('须补充原映射错误场景和至少三个变更键')
                if row['preset'] not in ('1', '2', '3'):
                    raise ValueError('预设应为 1、2 或 3')
                if not all(valid_pid(row[k]) for k in ('ref_pid', 'f6_pid')):
                    self.missing.append(f'{case} 缺少双侧游戏 PID')
                if not row['sync_note']:
                    self.missing.append(f'{case} 缺少相机、时间点与同帧依据')
                for key in ('ref_ini', 'f6_ini', 'ref_ui', 'f6_ui', 'ref_game_log', 'f6_game_log', 'f6_log'):
                    try:
                        evidence = self.file(row[key])
                        if key.endswith('_ini'):
                            compare_ini(evidence, row['preset'], expected, trial=key == 'f6_ini')
                    except ERRORS as exc:
                        self.missing.append(f'{case}.{key} {exc}')
                self.review(case, row['visual_review'])
                ref, trial = self.file(row['ref_raw']), self.file(row['f6_raw'])
                if ref in used or trial in used:
                    raise ValueError('同一录制不能复用于多个独立用例')
                used.update([ref, trial])
                width, height, white = dimensions(env)
                results[case] = pq.compare(ref, trial, width, height, white, self.out / (case + '.png'))
                if results[case]['all_rgb_identical']:
                    self.notes.append(f'{case} 所有 RGB 均相同，请独立检查原始录制来源')
                if not results[case]['within_limits']:
                    self.failed.append(case)
            except ERRORS as exc:
                self.missing.append(f'{case} {exc}')
        extras = set(tasks) - {k for k, _, _ in matrix.plan()}
        if extras:
            self.missing.append('未识别的用例 ' + ', '.join(sorted(extras)))

    def performance(self, env):
        runs = list(read_csv(self.file('runs.csv'), matrix.RUN_COLUMNS))
        samples = perf.group_samples(read_csv(self.file('samples.csv'), perf.SAMPLES))
        reports = self.report['runs'] = {}
        comparisons = self.report['groups'] = {}
        totals = defaultdict(list)
        caps = defaultdict(set)
        seen = set()
        for row in runs:
            key = perf.key_for(row)
            group, mode, run = key
            label = '/'.join(key)
            if group not in ('primary', 'high') or mode not in perf.MODES or not run.isdecimal():
                raise ValueError('无效采样标识 ' + label)
            if key in seen:
                raise ValueError('采样标识重复 ' + label)
            seen.add(key)
            if group == 'high' and not any(row[k] for k in matrix.RUN_COLUMNS[3:]) and key not in samples:
                continue
            try:
                cap = perf.number(row['cap_fps'], 'cap_fps')
                caps[group].add(cap)
                if not valid_pid(row['pid']):
                    self.missing.append(f'{label} 缺少游戏 PID')
                for name in matrix.RUN_COLUMNS[4:-1]:
                    try:
                        self.file(row[name])
                    except ERRORS as exc:
                        self.missing.append(f'{label}.{name} {exc}')
                values, detail = perf.validate_run(samples.get(key, []))
                cadence = perf.number(str(env.get('sample_interval_s', '')), 'sample_interval_s')
                if cadence <= 0 or detail['max_gap_s'] > cadence * 1.5:
                    self.missing.append(f'{label} 采样间隔有缺口')
                detail['metrics'] = perf.summary(values)
                reports[label] = detail
                totals[group, mode].append(values)
            except ERRORS as exc:
                self.missing.append(f'{label} {exc}')
        if set(samples) - seen:
            self.missing.append('存在未登记的采样组')
        for group in ['primary', 'high']:
            if group == 'high' and not caps[group]:
                continue
            if len(caps[group]) != 1:
                self.missing.append(f'{group} 各组帧率上限不同或未填写')
                continue
            cap = next(iter(caps[group]))
            modes = {}
            for mode in perf.MODES:
                recordings = totals[group, mode]
                if len(recordings) < 3:
                    self.missing.append(f'{group}/{mode} 缺少三次有效测量')
                    continue
                pooled = {k: [v for run in recordings for v in run[k]] for k in recordings[0]}
                modes[mode] = perf.summary(pooled)
            if len(modes) == len(perf.MODES):
                result = perf.evaluate(modes, cap)
                comparisons[group] = dict(cap_fps=cap, metrics=modes, **result)
                self.missing.extend(f'{group} {m}' for m in result['missing'])
                self.failed.extend(f'{group} {k}' for k, v in result['comparisons'].items() if not v['within_limits'])
        if 'primary' in comparisons and comparisons['primary']['cap_bound']:
            high = comparisons.get('high')
            if not high or (high['cap_fps'] and high['cap_fps'] <= comparisons['primary']['cap_fps']):
                self.missing.append('主组接近上限，必须补做不限帧或更高上限对照')
            elif high['cap_bound']:
                self.notes.append('更高上限组仍接近帧率上限，请人工判断是否需要不限帧对照')

    def review(self, item, state):
        if state == 'fail':
            self.failed.append(f'{item} 人工检查未通过')
        elif state != 'ok':
            self.missing.append(f'{item} 待人工复核')

    def manual(self, _):
        rows = list(read_csv(self.file('review.csv'), matrix.REVIEW_COLUMNS))
        index = {r['check']: r for r in rows}
        if len(rows) != len(index) or set(index) != set(matrix.CHECKS):
            raise ValueError('人工核验表缺项、重复或含未知项')
        for key, row in index.items():
            if row['method'] != matrix.CHECKS[key]:
                self.missing.append(f'{key} 人工检查内容被更改')
            self.review(key, row['review'])
            try:
                self.file(row['evidence'])
            except ERRORS as exc:
                self.missing.append(f'{key} {exc}')

    def finish(self):
        status = '超限或人工检查失败' if self.failed else '证据不完整' if self.missing else '已核对数据，待独立复核'
        self.report['status'] = status
        write_report(self.out, self.report)
        print(f'{status}。未满足 {len(self.failed)} 项，缺少或无效 {len(self.missing)} 项。')
        return 1 if self.failed else 2 if self.missing else 0


def dimensions(env):
    width, height = int(str(env.get('width'))), int(str(env.get('height')))
    white = perf.number(str(env.get('lab_white_nits')), 'lab_white_nits')
    if min(width, height) < 1 or not 0 < white <= 10000:
        raise ValueError('请确认分辨率与 CIELAB 参考白亮度')
    return width, height, white


def write_report(out, data):
    (out / 'report.json').write_text(json.dumps(data, ensure_ascii=False, allow_nan=False, indent=2)
                                     + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    init = sub.add_parser('init')
    init.add_argument('folder', type=Path)
    audit = sub.add_parser('audit')
    audit.add_argument('folder', type=Path)
    audit.add_argument('out', type=Path)
    audit.add_argument('--addon', type=Path)
    pair = sub.add_parser('pair', help='diagnostic only')
    pair.add_argument('ref', type=Path)
    pair.add_argument('trial', type=Path)
    pair.add_argument('out', type=Path)
    for name in ('width', 'height', 'lab_white_nits'):
        pair.add_argument('--' + name.replace('_', '-'), required=True)
    args = parser.parse_args()
    try:
        if args.command == 'init':
            matrix.init(args.folder)
            return 0
        args.out.mkdir(parents=True, exist_ok=False)
        if args.command == 'pair':
            result = pq.compare(args.ref, args.trial, *dimensions(vars(args)), args.out / 'delta.png')
            result.update(status='双文件诊断，不作为验收结论', ref_sha256=sha(args.ref),
                          trial_sha256=sha(args.trial), lab_white_nits=float(args.lab_white_nits),
                          width=int(args.width), height=int(args.height))
            write_report(args.out, result)
            return 0 if result['within_limits'] else 1
        job = Audit(args.folder, args.out)
        job.run(args.addon)
        return job.finish()
    except ERRORS as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    raise SystemExit(main())
