# HDR 接入与稳定组件核对

本次只评估项目专用的原神运行链。保留 F6 Launcher 的 **sm86 → Bridge → OptiScaler → FuFu** 顺序、原有 SR、DLSSG 宿主与 HoYoShade 滤镜阶段。不额外注入 ReShade，不提供 Bridge、sm86、FuFu、ReShade 的替换件或外部 XeFG 运行库。Opti 与 F6Mod 使用同次构建的配对文件。

## 兼容矩阵

指定源码基线为 Hyposelenia-Moon/DLSS5-F6-NEXT 的 `e781d74738be196a2e0e7c96b03c7deeb9a712f6`。通知里的旧版本号与历史表现不能证明候选件已兼容。原机正式文件、版本、哈希和实际加载情况均需现场核对。

| 组件 | 项目接口与保留要求 | 每次更新后的检查 | 实机版本及 SHA-256 |
|---|---|---|---|
| Bridge | Dx11FsrBridge 保留原 FSR → NGX 入口及深度、运动和画面尺寸 | FSR 状态，SR 输入尺寸、帧序、深度、运动矢量及时间连续性 | 待核验 |
| sm86 | dlssg_for_sm86 在 DLSSG 宿主内使用 XeSS，保持 3 个生成帧请求 | 日志和叠加层同时确认真实 4X、无外置 XeFG 及无额外呈现队列 | 待核验 |
| FuFu | 保留当前插件与帧率上限、隐藏 UI、0.999 等控制 | 在相同场景验证限帧、隐藏 UI、按键与其他插件控制 | 待核验 |
| Opti / F6Mod | F6 专用 Opti，HDR 接入点见下表，配套 ASI 必须匹配 | SR、三套预设、NR 双向切换、色域、菜单、性能和回滚 | 待核验 |
| ReShade | 保留项目 HoYoShade 实现、配置、滤镜执行位置与加载方式 | 对照超分前状态、滤镜顺序与实际模块。检查无重复 HDR 映射 | 待核验 |

| Opti 内部边界 | 更新时核对 |
|---|---|
| `OptiScaler/with_dx12/RenoContract.h`、`RenoNative.h` | 原始文件身份、目标着色器、资源槽及识别结果。遇到未知版本先重新确认映射，不沿用未经检查的偏移 |
| `RenoSettings.h`、`F6HdrRuntime.h` | 46 键及其原始值、预设、手动状态、当前所有者和实际提交记录 |
| `F6HdrBridge.h`、`dx11_with_dx12_sc.cpp` | 原生表面、传输声明和帧边界，检查 HDR 与 NR 不重叠 |
| `OptiScaler/dlssnr/DlssNr_Menu.cpp` 与 NR 后端 | 保留专用菜单和 FinishedPicture 位置，核对切换和当前显示状态 |

## 只读接口

在 Windows 上使用 PowerShell 7.4 或更高版本，从含 `tools/hdr/compat` 的目录执行。复制 `tools/hdr/compat/paths.example.json` 到本地记录目录，填写绝对文件路径或相对于该 JSON 的路径。JSON 中 Windows 路径可用正斜杠。工具只对指定文件读取 SHA-256、大小、PE 文件版本或必要的 INI 字段，不启动进程探测、不搜索目录、不部署、不写配置。命令中的重定向只用于保存报告，请选用新的文件名。

- `F6.HDR.paths/1` 输入包括六个二进制角色、`OptiIni`、`sm86Ini` 和 `HdrIni`。旧环境没有独立 F6-HDR.ini 时，在原始和回滚清单中将 HdrIni 留空。不同阶段须指向当时真正使用的路径。
- 以相同的 `extra.名称` 登记其他稳定文件，例如 FuFu 子插件、Bridge 配置、ReShade 配置、预设及自有辅助库。只对实际登记的文件作逐字节比较。变更项目内部文件名或多模块拆分时，调整本地路径表并保留角色名。
- `F6.HDR.inventory/1` 输出记录 `files`、`values`、`changes`、`pending` 和 `violations`。PE 未提供文件版本时显示“待核验”，可用原始发行记录和 SHA-256 人工确认。清单只保存文件名，提交前仍需核对隐私信息。

```powershell
$check = '.\tools\hdr\compat\Get-HdrCompatibility.ps1'
& $check -MapPath .\before-paths.json -Stage Capture > .\before.json
& $check -MapPath .\trial-paths.json -Stage Default -CompareTo .\before.json > .\trial.json
& $check -MapPath .\trial-paths.json -Stage NR -CompareTo .\before.json > .\nr.json
& $check -MapPath .\before-paths.json -Stage Rollback -CompareTo .\before.json > .\restored.json
```

四行分别在更新前、候选默认状态、NR 开启并保存后、回滚之后执行。每次查看 `$LASTEXITCODE`，1 表示不一致或命令错误，2 表示缺少数据，0 仅说明已核对登记的静态文件和配置。所有阶段的运行时结论始终待核验。

## 更新和回滚

1. **冻结基线。** 用 Capture 保存原机清单，另备份原始文件和配置。清单本身无法还原文件。核对 `Dx11Upscaler=dlss_12`、FrameGen 的 `Enabled=true`、`External=false`、`FGInput=Upscaler`、`FGOutput=DLSSG`，以及 NR 的 `FinishedPicture=true`、`GenshinPresentPipeline=false`。另外核对 sm86 的 `[FrameGeneration]` 下 `Engine=XeSS` 和 `MaxGeneratedFrames=3`。保留原有 DLSSG 插值请求，不用其数值推算 sm86 倍率。
2. **隔离试用。** 在独立副本中按候选清单核对 Opti、F6Mod 哈希及配置改动。Default 比较模式只允许 Opti、F6Mod、OptiIni、HdrIni 的哈希发生变化，同时检查 NR 关、HDR 开、预设 1、高级、中文和 UI 400。NR 模式检查 NR 开及稳定位置。工具无法从持久化的 HDR 开关推断 NR 启用时实际采用的 HDR 源。
3. **逐组件升级。** 新版仅进入隔离副本，每轮只改一个项目组件及其配套件。原检测会列出对应的哈希差异。提交项目维护方确认代码来源、配置差异、ABI 与数据语义，再按矩阵逐项回归。上游若改变数据结构、阶段顺序或资源槽，先更新对应边界和检测规则，再复测。确认前保留旧基线，不把变化的文件直接登记成已兼容。
4. **实机回归。** 记录同局 PID、构建、各模块实际加载路径和哈希、启动顺序、4X 证据以及原始参考与候选的画面和性能。按《HDR2-实机验收》执行。人工核对没有未登记的外置库。若出现黑屏、误映射、双重处理、稳定组件变化或性能超限，应停止使用候选版本。
5. **恢复。** 退出游戏，恢复原先整套配对文件、配置和启动器选择，确认候选新增项不再被加载。Rollback 要求登记的所有角色与原机清单哈希一致。重新启动后核对加载状态、原有功能及性能。受保护文件发生变化时保留两份清单和日志，交由维护方核实。

## 本地脚本验证

`pwsh -NoProfile -File .\tools\hdr\compat\Test-HdrCompatibility.ps1` 使用随附配置和临时测试输入，覆盖外置 XeFG 误配、NR 位置、UI 亮度、sm86 配置漂移及回滚差异。未提供原机二进制时，结果应保持待核验。测试数据只写入源码树的 `build/hdr-compat-tests`，不构成真机证据。
