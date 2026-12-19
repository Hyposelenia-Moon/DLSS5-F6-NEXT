# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate capture manifests from the acceptance reference, independent of runtime settings."""
import csv
import json
from pathlib import Path

from performance import KEY, MODES, SAMPLES

with Path(__file__).with_name('keys.csv').open(encoding='utf-8-sig', newline='') as stream:
    KEYS = list(csv.DictReader(stream))
DEFAULTS = {row['key']: row['default'] for row in KEYS}
SCENES = ('highlights', 'night', 'dark', 'video', 'ui')
COMBOS = [
    ('highlights', 'ToneMapPeakNits=800 ToneMapGameNits=425 NativeFilmicStrength=75 ColorGradeHighlights=45'),
    ('night', 'ToneMapScaling=1 BloomStrengthV2=70 LUTStrength=50 ColorGradeSaturation=60'),
    ('dark', 'SceneGammaCorrection=2 ColorGradeExposure=1.15 ColorGradeContrastShadows=80 ColorGradeShadows=60'),
    ('video', 'ToneMapVideoNits=800 ToneMapUINits=350 GammaCorrection=2 ColorGradeContrast=40'),
    ('ui', 'ToneMapUINits=250 GammaCorrection=0 SceneGammaCorrection=2 BloomStrengthV2=0'),
    ('highlights', 'ToneMapScaling=1 ColorGradeHighlightSaturation=60 ColorGradeBlowout=25 ColorGradeHueShift=40'),
    ('night', 'ToneMapScaling=1 ColorGradeHueCorrection=25 ColorGradeSaturationCorrection=75 ColorGradeHueShift=60'),
    ('dark', 'ColorGradeAdaptationContrast=50 ColorGradeContrast=60 ColorGradeContrastShadows=100 ColorGradeStrength=50'),
    ('highlights', 'ToneMapType=2 SDRFilmicToneMapGameNits=125 SDRFilmicToneMapScaling=1 SDRFilmicColorGradeHighlights=65'),
    ('night', 'ToneMapType=2 SDRFilmicLUTStrength=50 SDRFilmicColorGradeSaturation=60 BloomStrengthV2=70'),
    ('video', 'VideoAutoHDR=0 ColorGradeContrastHighlights=80 ToneMapPeakNits=800 SceneGammaCorrection=0'),
    ('ui', 'ToneMapType=2 SDRFilmicColorGradeExposure=0.95 ToneMapUINits=350 GammaCorrection=2'),
]
CHECKS = {
    'preset': '三套预设独立写入、切换、重新启动、逐项与全部重置，只影响目标段',
    'gamma': '两种伽马的关、2.2、2.4 分别落盘为 0、1、2，重启后回读',
    'linkage': '逐项检查灰显、语言、模式切换、SDR Filmic 17 项与普通项的独立性',
    'lut': '有有效输出 LUT，关闭再开启，核实 DumpLUTShaders 实际文件',
    'video': '比较同场景视频与非视频内容，检查视频峰值与自动识别',
    'stages': '逐项核对原始及重做的阶段矩阵、输入输出、顺序和中间结果',
    'default': '默认 NR 关、RenoDX HDR 开，默认 UI 400，核实实际 4X 来源和稳定链',
    'automatic': '连续切换 NR 至少两轮，不重启，逐帧确认唯一 HDR 和旧处理停止',
    'manual': '手动关闭后重启，确认设置保留、停止增强、原生 PQ 直通，再开启后重启确认恢复',
    'native_pq': '两侧游戏与 Windows HDR 开启，原生 R10/PQ/BT.2020，验证 SDR 输入直通',
    'addon': '核实原件版本、授权和哈希，确认公开包无私有原件，候选无第二个映射模块，校验失败停用增强',
    'nr_write': '核对 FinishedPicture 真实 HDR 写入和撤销，区分已请求与已写入，外部插件冲突不叠加',
    'pr': '目标上游正式 PR 可审查且非草稿，提交与洁净构建日志、配置生成、测试及产物清单一致',
    'package': '核对 filelist.json、全部文件 SHA-256、配对 DLL/ASI，无旧文件、私有配置或外部 XeFG',
    'launcher_import': '空白或隔离 Launcher 实际导入，保留完整日志，检查无异常与 NullReferenceException',
    'launcher_restart': '退出再启动 Launcher，选择 F6-HDR-20261219 槽和预设，退出重开后选择保留',
    'launcher_binding': '启动前检查绑定，启动后按 PID 核实实际加载的模块路径、版本、哈希与预设',
    'launcher_rollback': '退出游戏并回滚，重启 Launcher 和游戏，核对原配置、组件清单及无残留',
    'zero_errors': '自测与独立复测无黑屏、闪烁、错误映射、崩溃、菜单异常及未闭环 P0/P1',
    'conflict': '双开配置启动，NR HDR 优先，菜单、日志与实际执行一致',
}
ENVIRONMENT = ('gpu', 'driver', 'cpu', 'ram', 'display', 'display_hdr', 'hdr_metadata',
               'game_version', 'quality', 'capture_method', 'input_timing', 'reference_hardware',
               'reference_driver', 'reference_setup', 'launcher', 'bridge', 'sm86', 'fufu',
               'opti_ref', 'opti_f6', 'reshade', 'control_settings', 'scene_route', 'background',
               'lut_sha256', 'cap_agreement', 'sample_interval_s', 'width', 'height', 'lab_white_nits',
               'game_hdr', 'native_signal', 'pr_url', 'pr_commit', 'build_commit', 'build_environment',
               'package', 'package_sha256', 'launcher_slot', 'launcher_log')
FRAME_COLUMNS = ('case', 'scene', 'changes', 'preset', 'sync_note', 'ref_raw', 'f6_raw', 'ref_ini',
                 'f6_ini', 'ref_ui', 'f6_ui', 'ref_game_log', 'f6_game_log', 'f6_log', 'visual_review', 'ref_pid', 'f6_pid')
RUN_COLUMNS = KEY + ('cap_fps', 'recording', 'overlay', 'game_log', 'runtime_log', 'config', 'background_log', 'pid')
SIGNOFF_COLUMNS = ('role', 'reviewer', 'date', 'pid', 'commit', 'package_sha256', 'report', 'signature', 'result')
ROLES = ('author', 'acceptance')
REVIEW_COLUMNS = ('check', 'method', 'evidence', 'review')


def plan():
    for scene in SCENES:
        yield f'baseline_{scene}', scene, ''
    for row in KEYS:
        key = row['key']
        filmic = row['group'] == 'filmic'
        changes = ['ToneMapType=2'] if filmic else []
        if key.endswith(('HighlightSaturation', 'HueCorrection', 'HueShift')):
            changes.append(('SDRFilmic' if filmic else '') + 'ToneMapScaling=1')
        for column in ('default', 'alternate1', 'alternate2'):
            if row[column]:
                yield key + '_' + column, row['scene'], ' '.join(changes + [f'{key}={row[column]}'])
    for index, (scene, changes) in enumerate(COMBOS, 1):
        yield f'mix_{index:02}', scene, changes
    # The actual failed combination must be supplied by the operator, never guessed.
    yield 'reported_failure', '', ''


def write_csv(file, header, rows):
    with file.open('x', encoding='utf-8-sig', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(header)
        for fields in rows:
            writer.writerow([*fields, *([''] * (len(header) - len(fields)))])


def init(root):
    root.mkdir(parents=True, exist_ok=False)
    (root / 'environment.json').write_text(
        json.dumps(dict.fromkeys(ENVIRONMENT, ''), indent=2) + '\n', encoding='utf-8')
    write_csv(root / 'frames.csv', FRAME_COLUMNS, ((*case, 1) for case in plan()))
    write_csv(root / 'review.csv', REVIEW_COLUMNS, CHECKS.items())
    write_csv(root / 'runs.csv', RUN_COLUMNS,
              ((group, mode, run) for group in ('primary', 'high') for mode in MODES for run in (1, 2, 3)))
    write_csv(root / 'samples.csv', SAMPLES, [])
    write_csv(root / 'signoff.csv', SIGNOFF_COLUMNS, ((role,) for role in ROLES))
