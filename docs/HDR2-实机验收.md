# F6 原神 HDR 实机验收

本工具在本地核对两次独立采集的画面、配置和性能，输出逐帧统计、差异图及缺项清单。它不控制游戏，不注入插件，不代替实机采集或验收方签字。单元测试使用的合成数据仅验证计算。

## 1. 准备

在含 `tools/hdr/acceptance` 的目录运行。需要 Python 3.11 或更新版本及 NumPy 1.24 或更新版本。所有输入采用 UTF-8。工具只读取原始 addon 的文件大小和 SHA-256，不执行它。

```powershell
$tool = '.\tools\hdr\acceptance\audit.py'
python -X utf8 -B .\tools\hdr\acceptance\test_audit.py -v
python -X utf8 -B $tool init D:\F6-test\session01
```

`init` 创建新目录及下面六份空表。表内证据路径相对于本次记录目录，原始文件放在目录内，同一会话的配置、日志和录屏可以共享。不要把整份游戏目录、登录信息或不相关的私人文件作为附件。

| 文件 | 如何使用 |
|---|---|
| `environment.json` | 在测试前锁定硬件、驱动、原机环境、游戏版本、画质、显示器、HDR 元数据、角色和路线、后台负载、各组件版本、控制项来源与双方约定 |
| `frames.csv` | 逐行填写原始与重做的画面、同帧依据、双侧菜单截图、配置和日志 |
| `runs.csv` | 每段采样登记上限、整段录屏、叠加层截图、游戏日志、运行日志、配置及后台记录 |
| `samples.csv` | 按时间录入同一段 F6 叠加层原始读数，保留未四舍五入的可用精度 |
| `review.csv` | 保留管线追踪、实际 4X 来源、重启前后、双向开关、互斥、菜单、LUT、视频等人工检查的文件路径和结论 |
| `signoff.csv` | 分别登记交付方自测和验收方独立复测，绑定两份报告、签字记录及同一构建 |

### R2 补充口径（一）与送验身份

1. 两侧都启用游戏原生 HDR10 和 Windows HDR。在 `environment.json` 填写 `display_hdr` 与 `game_hdr` 为 `on`，`native_signal` 为 `R10G10B10A2/PQ/BT.2020`。手动关闭增强后，原生 PQ 画面应直通。重启后再开启，分别检查持久化。单独验证 SDR 输入时直通。记录 NR 实际写入、旧处理停止、冲突检测和单一所有者。
2. `pr_url` 填目标仓库 Hyposelenia-Moon/DLSS5-F6-NEXT 的正式 GitHub PR 链接。`pr_commit` 与 `build_commit` 填同一个 40 位小写提交哈希。`build_environment` 记录干净源码基线、构建工具和版本。`package` 指向实际送验覆盖包，`package_sha256` 填小写 SHA-256。保留 PR 非草稿状态、洁净构建、文件清单和配对哈希的证据。不得将私有原件或现场原始记录提交到公开 PR。
3. 在隔离 Launcher 实际导入，填 `launcher_slot` 为 `F6-HDR-20261219`，`launcher_log` 指向本次会话 UTF-8 日志。先退出重启，再选槽和预设。再次重启检查选择保留。记录启动前绑定、实际游戏 PID、模块版本和哈希。退出并回滚后重启核对原环境。发现 NullReferenceException 时工具判失败，其余异常和遗留文件仍须人工检查。
4. `frames.csv` 中的 `ref_pid`、`f6_pid` 和 `runs.csv` 中的 `pid` 均为对应游戏进程的十进制正整数。对照日志和采集时间，防止混用进程。保留 `review.csv` 的检查项目与方法，逐行填写 `evidence` 相对路径和 `review` 结果。
5. `signoff.csv` 分为 `author`、`acceptance` 两行。填写不同的签署人标识、日期（YYYY-MM-DD）、对应游戏 PID、送验提交和包哈希，以及各自复测报告与签字记录的相对路径。两方签字记录分文件保存。人工结论均用 `ok` 或 `fail`，未完成留空。工具离线核对字段、文件和哈希，PR 真实性、现场实际加载、签字有效性及结论仍须独立复核。

**先建立原始参考。** 在实机原环境验证唯一参考文件 `renodx-genshin.addon64`，版本 0.2026.1012.0135，812,032 字节，SHA-256 为 `ed918803051ea246cca8c693eeb6bf427b72dda974475f54504e4bee2f9f1c23`。从原机参数开始，只把 `ToneMapUINits` 从 300 调成 400。按 `tools/hdr/acceptance/keys.csv` 核对 46 个默认值。保存原环境配置、运行记录和参考帧。无法运行原环境时记为缺项，替代参考需要双方另行约定。

**再独立录制重做版本。** 保持原有 F6 Launcher 启动链、DLSSG 宿主、sm86 XeSS 4X、SR、桥、FuFu 和 ReShade 结构。不要同时加载外置 RenoDX 处理同一帧。画质对照双方都关 NR，保持相同场景、相机、分辨率、HDR 元数据、LUT、游戏时间和采集位置。在 `environment.json` 填 `display_hdr` 为 `on`，`width`、`height` 为实际像素尺寸，`lut_sha256` 为双方使用的同一输出 LUT 的文件哈希。核对实际加载日志，单凭文件存在不能证明管线启用。

## 2. 对照画面与菜单

模板有 151 行。每个用例先恢复指定参考配置，再仅应用 `changes` 列的空格分隔键值。额外的前置开关用于让对应控件生效。不要把上一个用例的调整带入下一行。

- 5 个固定场景分别为高光或雪地、夜景彩灯、暗部、过场视频和 HUD。每项均应记录场景坐标、机位、游戏内时间或视频时间码。
- 133 个逐项用例覆盖 3 个基础、26 个可见、17 个 SDR Filmic 键及相应档位。普通组用 RenoDRT，SDR Filmic 组用 `ToneMapType=2`。高光饱和度、色相恢复和高光纯度偏移采用对应组的 PsychoV。场景与界面伽马的原始值 0、1、2 对应关、2.2、2.4。
- 12 个固定组合每次修改至少三个参数。`reported_failure` 一行另填原先发生错误的实际场景和多键值。缺失时保留空白，不能用猜测参数代填。
- `preset` 为 1、2、3。两侧 INI 分别提供原始文件中 `[genshin-native-lut-hdr-v4]` 和选中的 `[genshin-native-lut-hdr-v4-presetN]` 段，重做侧还需 `[F6HDR]` 的 `Enabled=1`、`Preset=N`。建议仅导出对应段，保留实际数值。工具比对全部 46 键。若原设置没有写出某个默认值，不能自行补填为实测，须留存原始证据以便复核。
- 逐一对比单项重置、重置全部、三套预设隔离保存、设置模式、语言、切换和重启。记录灰显、LUT 实际导出、视频识别与非视频画面行为。将测试过程、截图和证据索引填入 `review.csv`。

### 同帧采集

从两条管线相同的最终呈现位置，分别无损导出连续至少 5 个已配对的稳定帧。每侧每用例一个无文件头的二进制串，格式为 DXGI_FORMAT_R10G10B10A2_UNORM、BT.2020、全范围 ST 2084 PQ。每像素一个小端 32 位字，从低到高为 R10、G10、B10、A2。逐行自上而下紧排，去掉 GPU 行对齐填充，依时间顺序拼接。每帧大小为宽 × 高 × 4 字节，两个流必须等长。以 3840 × 2160 为例，每帧为 33,177,600 字节，151 个用例两侧各 5 帧约需 46.7 GiB，录屏另计。

保留采集工具、帧号和时间码，在 `sync_note` 中说明如何一一配对。不得把 SDR 截图、有损视频、scRGB 或有限范围 YUV 直接作为 PQ 原始流。若双方采用 scRGB 或其他约定口径，应另外明确转换和验收方式。不要把同一录制复制给两侧。

### 从无损 RGB16 PNG 还原原始码值

原机按 `reference-frames/<addonver>/<scene>/<case>/` 保存 `frame-01.png` 至 `frame-05.png`，更多帧按时间顺序编号。一并保存 `settings.png` 和 `metadata.json`。重做侧另存一套记录。按采集清单在 `metadata.json` 中记录以下内容。

- 采集日期、addon 版本及哈希、ReShade 和配置文件哈希、运行日志路径及哈希。
- 游戏版本、分辨率、HDR 状态与元数据、场景、时间、天气或剧情状态、机位。
- 全部 46 键的值或与约定默认值的差异、预设编号、Dump 与 LUT 状态。
- 采集工具和版本、采集点、显示链路、编码方式、帧顺序与同步依据。

仅当采集工具将原始 10 位 PQ 码值无损封装为 16 位 RGB PNG，且写入了全范围 BT.2020 / PQ / RGB 的 cICP 标记 `9,16,0,1` 时使用此步骤。将 FFmpeg 加入 PATH，以下示例在采集方确认采用高位对齐时使用。脚本从命令行依次读取文件，输出目录必须尚不存在。

```powershell
python -X utf8 -B .\tools\hdr\acceptance\test_png_to_r10.py -v
$frames = 1..5 | ForEach-Object { '.\original\frame-{0:D2}.png' -f $_ }
python -X utf8 -B .\tools\hdr\acceptance\png_to_r10.py --packing msb10 --out .\ref-converted @frames
```

由采集方确认 `--packing`，不要试出一个能运行的选项。对原始码值 n，`msb10` 存储 n × 64，`lsb10` 存储 n，`scaled10` 存储 round(n × 65535 / 1023)，`repeat10` 存储 n × 64 + floor(n / 16)。脚本逐通道核对可逆性，按原值输出，Alpha 固定为 3，不做色调映射。未标记、编码未知、非可逆 16 位、SDR 或 scRGB 帧须重新确认采集方法，禁止修改色彩标签后送验。

两侧分别执行，保留原图及 `conversion.json` 中的帧顺序、输入和输出 SHA-256、尺寸、编码与解码工具版本。将两个 `frames.raw` 的相对路径分别填入 `frames.csv` 的 `ref_raw` 和 `f6_raw`。转换自测只验证码值还原，实机画质仍按下文逐帧核对。

### 逐帧核对

用 `lab_white_nits` 明确双方同意的 D65 参考白亮度，单位为 cd/m²。该值影响 ΔE2000，不能按画面或按峰值动态归一化。以下独立诊断以 203 为示例，仅当双方同意时才使用该值。

```powershell
python -X utf8 -B $tool pair .\ref.raw .\f6.raw D:\F6-test\pair01 --width 3840 --height 2160 --lab-white-nits 203
```

按 ST 2084 解码每通道绝对亮度，再由 BT.2020 转 XYZ，按固定参考白得到 CIELAB。使用 CIEDE2000，三个权重均为 1。忽略 Alpha。每帧都要求平均 ΔE ≤ 0.5、最大值 ≤ 2.5、ΔE ≤ 1 的像素至少 99%，且 RGB 三通道均相差不超过 1 LSB 的像素至少 99%。某帧超限不会被平均掉。灰度 PNG 显示各像素跨帧最大色差，黑色为 0，白色表示 2.5 或更高。

另外检查色偏、色带、削顶、暗部、HUD 白点和动态范围。将 `visual_review` 和 `review` 的人工结论填为 `ok` 或 `fail`，未确认保留空白。比对最终像素不能证明着色器阶段顺序，须另附原始及重做的阶段追踪和可导出的中间结果。

## 3. 比较帧率与延迟

先约定测试上限和等间隔采样周期 `sample_interval_s`，例如每秒读取一次叠加层就填 1。双方使用相同路线、画质、分辨率、上限及后台负载。每种状态至少 3 次独立测量，每次首末时间差至少 30 秒。例如每秒一行，从 0 到 30 秒应有 31 个时间点。保留连续录屏和每次起止时间。

| mode | 运行状态 |
|---|---|
| ref_off / ref_hdr | 原环境，NR 关，原 RenoDX HDR 分别关闭与开启 |
| f6_off / f6_hdr | 重做，NR 关，手动关闭 HDR 与开启 RenoDX HDR |
| f6_nr | 重做，NR 开且仅 NR HDR 生效，位置为 FinishedPicture |

`group` 填 `primary` 或 `high`，`run` 填重复编号。`cap_fps` 为上限，0 表示不限帧。两个 CSV 的组别、模式和编号必须一致。主组无上限或未触顶时可将可选高上限组的证据栏留空。四种开关状态输出中位数都达到上限 99% 时，工具要求更高上限或不限帧对照。还需人工核实是否持续触顶。

在 `samples.csv` 填 `elapsed_s` 和完整读数。所有 `_ms` 列均为毫秒。

| 字段 | 含义 |
|---|---|
| api_precision_mode / output_fps / base_fps | 顶部 API、精度、模式原文，输出和基础 FPS |
| frame_ms / avg_frame_ms / dlss_sr_gpu_ms | 帧耗时、平均帧耗时、DLSS 超分 GPU |
| reflex_ms / input_display_ms | Reflex 和另行实测的输入至显示延迟 |
| pre_gpu_ms / simulation_ms / queue_ms / present_ms / driver_ms | GPU 前时间、模拟、渲染队列、呈现、驱动 |
| gpu_render_ms / gpu_active_ms / sr_gpu_ms | GPU 渲染、GPU 活跃、SR GPU |
| nr_gpu_ms / nr_reconstruction_ms / mod_gpu_ms | NR GPU、NR 重构 GPU、MOD GPU |
| cpu_render_ms / source_cpu_table | CPU 渲染、源帧 CPU 延迟表原文 |
| reshade_before_sr / other_fields | ReShade 超分前状态、其余实际显示字段 |

无数据时填写“未显示”或“未执行”，不要填 0。输出帧率必须实测。其他可量化的延迟字段可另加 `_ms` 列，工具自动统计。使用同一采样频率与时长，报告逐轮统计和合并原始样本的中位数、线性插值 p95。NR 组单列实测值，避免把不同状态的开销混入 HDR 净增量。

- 参考与重做各用关减开得到 FPS 降幅。重做降幅最多高出参考降幅 max(参考关闭 FPS × 1%, 2 fps)，开启后的绝对 FPS 不低于参考开启的 99%。
- 阶段用原始开启值作为对照。同名参考字段不可用时才用重做关闭值，并标明来源。中位数容差为 5% 与 0.5 ms 中较大者，p95 容差为 10% 与 1 ms 中较大者。
- Reflex 与输入到显示延迟再取更严格的中位数 +1 ms 和 p95 +5%。无同口径原始延迟时列为缺项，不能用 FPS 推导延迟。检查后台干扰、参考开关是否有显著差异以及各项异常。

## 4. 出具核对记录

以下命令使用新的报告目录，保留输入和既有报告。将示例 addon 路径换成本机已核对的参考文件。

```powershell
python -X utf8 -B $tool audit D:\F6-test\session01 D:\F6-test\report01 --addon D:\reference\renodx-genshin.addon64
```

`report.json` 包含输入文件哈希、逐帧统计、各次采样、组间阈值和控制来源。`failed` 列出超限或人工失败项，`missing` 列出缺失及不合格输入，`review` 列出需追查的相同画面等情况。退出码 1 表示有超限或人工失败，2 表示证据不完整或输入错误，0 表示已完成所选核算。双文件诊断不审核完整性。文件指纹不能证明实际加载、采集时刻或人工结论的真实性，必须结合原始日志、录屏和双方现场复测判定。
