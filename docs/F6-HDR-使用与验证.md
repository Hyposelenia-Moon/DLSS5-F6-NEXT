# 原神原生 HDR10 接入与验证

Windows HDR 和游戏原生 HDR10 都要开启。保留 DLSSG、sm86 和项目专用的渲染链。F6 在游戏原生 DX11 调用点接入五个原程序，不生成 SDR 转 HDR 曲线。SDR 输入、原件异常、外置原版插件已加载或目标游戏不匹配时，内置增强停用。支持范围和原作者授权见 [管线与参数](HDR2-原始管线与参数.md)。

## 从干净源码构建

请在 Windows x64 上用 VS 2022 C++、MSVC v143、Windows SDK 10.0.26100.0、PowerShell 7.4+ 和 Python 3.11+。从新的 Git 工作树根目录运行。工作树须干净，且尚无 build/release 目录。使用自定义工具链时可指定 -Kit、-Toolset 或 -SdkVersion。

```powershell
pwsh -NoProfile -File tools/hdr/Build-F6Hdr.ps1 -Jobs 5
$out = 'build/release/out'
python -X utf8 -B tools/hdr/launcher/overlay.py build --bin $out --out build/launcher/public.zip
python -X utf8 -B tools/hdr/launcher/overlay.py verify build/launcher/public.zip
```

这会从设置源码编译生成器，在空目录写出三套预设，核对样例，在同一提交下编译 OptiScaler.dll 和 F6Mod.asi，检查两个导出并生成 build-manifest.json。组包器只取清单中对应的三个文件，重新生成 Opti 配置、版本元数据、预设、filelist.json 和 ZIP 的校验文件。公开构建不含原件，不能独立启用增强。详见 [Launcher 导入、选择、缓存和回滚](R2-Launcher.md)。

## 内部资源与隔离运行

1. 在有权使用原件的测试环境中，把下方的 $reference 指向 v1 参考 ZIP。内部组包器读取原件、三份许可记录和选定的渲染数值。它不导入个人路径、配置数据库、整份历史 INI、旧槽或旧缓存。只有独立原件时，把原件和三份原始署名文件放在同一目录并改传 .addon64 路径，此时仅生成基础测试配置。
2. 仅在与原环境无共享写入的隔离副本中导入一个包。使用独立的同名构建和配置。保留 sm86 → Bridge → OptiScaler → FuFu、DX11、dlss_12、Upscaler 输入和 DLSSG 输出、项目滤镜与 HoYoShade。sm86 的 Engine=XeSS、MaxGeneratedFrames=3 保持不变。不得同时运行独立 RenoDX addon 或额外注入 ReShade。核对宿主提供的库路径和滤镜依赖。请先查阅 [Launcher 限制](R2-Launcher.md)，尤其是内置 MI 与旧缓存。
3. 启动前比对生效目录中的 DLL、ASI、F6-HDR.ini、F6-HDR/reference.bin 与清单。游戏版本或渲染环境变化时检查 [组件接口与回滚](HDR2-组件接口.md)。原件错误可在修复后关开增强重试。日志中的 verified 仅表示资源校验和创建成功。
4. 在 Insert → NR → HDR → RenoDX HDR 核对 [46 键和预设](HDR2-菜单与46键.md)，默认 NR 关、RenoDX 开、UI 400。依次检查 NR 打开、关闭、手动关闭增强、切预设和重新启动。发生错误时保留原始日志并停止该轮测试。按 [实机验收](HDR2-实机验收.md) 单独采集同场景两侧记录。

```powershell
$reference = 'D:\F6-test\F6-RenoDX-HDR-参考包-20261219.zip'
python -X utf8 -B tools/hdr/launcher/overlay.py build --bin $out --reference $reference --out build/launcher/internal.zip
python -X utf8 -B tools/hdr/launcher/overlay.py verify build/launcher/internal.zip --internal
```

## 开发测试

用 x64 VS Developer PowerShell，安装 NumPy 和 FFmpeg。下面的 $addon 是未修改的原件路径。按本机实际显卡编号调整 -Adapters，省略时仅测 WARP。没有原件请改用 ./tools/hdr/Test-F6Hdr.ps1 -PublicOnly。测试目录可能含原件副本，不能公开。

```powershell
$addon = 'D:\F6-test\renodx\renodx-genshin.addon64'
python -X utf8 -B tools/hdr/acceptance/audit.py init build/hdr-cases
./tools/hdr/Test-F6Hdr.ps1 -Reference $addon -Adapters 0,1 -Matrix build/hdr-cases/frames.csv
pwsh -NoProfile -File tools/hdr/compat/Test-HdrCompatibility.ps1
python -X utf8 -B -m unittest discover -s tools/hdr/acceptance -v
```

## 调用顺序记录

仅在专项采集的 Launcher 进程环境设 `F6_HDR_TRACE_FRAMES=120`。可选 1 至 600，默认关。重启独立进程重新采集。常规性能测试须关闭该选项。可用 `python -B tools/hdr/acceptance/hdr_trace.py F6.log --pid 1234` 核查本局日志。将 1234 换为真实 PID，某分支未覆盖或序列异常时返回 2。按 PID 选择本局 F6 日志，检索 `F6 HDR calls pid=`。frame 是源呈现成功的局部计数，generation 是提交该帧参数的版本。每帧最多记录 128 次事件。TRUNCATED 表示本帧序列不完整，EMPTY 表示未观察到调用。

- LUT2、LUT1、LUT0、Bloom 对应三种查找表和泛光。UI 和 Video 区分常规和视频常量组。MarkerA、MarkerB 对应两个视频标记，可能被当前模式忽略。
- BeforeSR 为进入滤镜阶段，SR 和 SR_OK 或 SR_FAILED 为超分调用及返回。未观察到的阶段须结合实际路径核实，不补写顺序。核对同帧调用与原版捕获、帧边界、叠加层和 GPU 记录。
- 创建期的 game program crc 表示已识别。shader submissions mask 表示该参数版本的累计提交种类。FinishedPicture 的 orderedWrite 和 hdrWrite 分别标明 NR 有序写入与原生 HDR 写入条件。这些 CPU 日志不能单独证明 GPU 完成、最终色彩、视频内容或原版等效。
