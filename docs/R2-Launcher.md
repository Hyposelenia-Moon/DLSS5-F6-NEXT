# F6 Launcher 1.5.0 的独立构建和隔离验证

本次覆盖包为原神增加 **F6-HDR-20261219** 版本和同名配置。Launcher 内部构建 ID 为 `F6/F6-HDR-20261219`。导入后仍需为原神选中这两项。包内不写 `state.json`，不带用户数据库、个人 profile、现成的缓存或旧槽。

## 重新生成

使用干净源码对应的 x64 Release 输出。`OptiScaler.dll` 和 `F6Mod.asi` 须来自同次构建，后者由 `MiAsiHost.cpp` 从 DLL 同目录查找并核对接口和编译指纹。HDR 模板由设置测试程序生成，默认 NR 关闭、RenoDX 请求开启、界面亮度 400。稳定框架使用 `dlss_12`、`FGInput=Upscaler`、`FGOutput=DLSSG`、`External=false`。NR 使用 `FinishedPicture=true`、`GenshinPresentPipeline=false`。保留项目的 Bridge、sm86、FuFu 和 HoYoShade。4× 还依赖原机 sm86 的 `Engine=XeSS` 和 `MaxGeneratedFrames=3`，预设值本身不能证明实际倍率。

从工程根目录运行，生成路径须为新文件。下例中的 `$out` 指向本轮配对构建输出目录，目录应含同次生成的 `F6-HDR.ini` 与 `build-manifest.json`。`$reference` 指向获授权的本机原件或参考 ZIP。正式交付应同时提供真实的构建提交、PR 号、构建环境和校验记录。

```powershell
python tools/hdr/launcher/overlay.py build --bin $out --out build/launcher/public.zip
python tools/hdr/launcher/overlay.py verify build/launcher/public.zip
python tools/hdr/launcher/overlay.py build --bin $out --reference $reference --out build/launcher/internal.zip
python tools/hdr/launcher/overlay.py verify build/launcher/internal.zip --internal
```

有正式 PR 后在两条 build 命令中增加 `--pr` 和实际编号。脚本从 Git 获取提交号，比对构建清单和三个输出的 SHA-256。使用 v1 参考 ZIP 可按白名单重建原机 SR、Bridge、滤镜、NR 和叠加层参数，不带机器路径和旧配置文件。直接提供原件和三份署名文件仅生成最小的功能测试预设，不用于原机画面对照。公开包不含原件。内部包仅限本机测试，禁止公开分发。内部模式把 812,032 字节的 `renodx-genshin.addon64` 原样保存为 `F6-HDR/reference.bin`，同时保留 `NOTICE-RenoDX-genshin.txt`、`NOTICE-RenoDX-genshin-permission.png` 和 `PROVENANCE.md`。原件版本为 `0.2026.1012.0135`，SHA-256 为 `ED918803051EA246CCA8C693EEB6BF427B72DDA974475F54504E4BEE2F9F1C23`。缺少原件时不能验收 RenoDX 映射。内部测试前确认 Windows HDR、游戏原生 HDR10 和目标显示器均已启用，独立的同名 ReShade addon 应保持停用。

## 导入、选择、升级和回滚

1. 使用独立的便携 Launcher 接收目录，确认便携数据目录、数据库和 cache 都在本轮副本内。先记录原神原来的构建、配置和 NR 选择。可用干净空白副本验证导入，完整游戏测试仍需项目专用组件和运行库。
2. 在“全局插件”页等待本地目录加载完成，再导入通过校验的 ZIP。不要覆盖游戏目录。若出现读取失败或异常，保存该次日志和 `filelist.json`，中止该轮验收。
3. 进入原神的 OptiScaler 页，在 **F6** 卡片的版本下拉框选择 **F6-HDR-20261219**，确认“使用中”。再选同名配置并应用。只改配置不会选中构建。退出并重新打开 Launcher，复查两项选择。
4. 检查原神的实际 DLL 路径、同目录 ASI、HDR 配置及内部资源。检查实际游戏 profile 和主配置的 NR、SR、帧生成字段。已选择独立 NR 时，实际 DLL 可能来自 `cache/games/<GameBiz>/OptiRuntime/<构建ID哈希>/`。旧缓存里的配置和资源可能保留。不能根据库目录已更新判断实际加载路径。确认项目专用依赖齐全后才进入游戏验收。
5. 每轮升级从新构建生成，在新隔离目录验证。固定版本名称重导入会写入同一槽和同名预设，可能覆盖当前配置。不要将旧测试槽、旧配置或缓存复制进新包。
6. 退出游戏，恢复原有构建、配置及 NR 选择。若原环境从未变动，可直接切回原 Launcher。清理隔离副本时只移除本轮创建的构建、对应游戏缓存和同名预设。1.5.0 的 `OptiScalerPresets.Delete` 只删 INI，需检查 `OptiScaler/presets/F6-HDR-20261219.meta.json` 残留。重启后确认没有本轮绑定，复查原有组件哈希。

## 旧包为什么没有新选项

[Launcher v1.5.0 源码](https://github.com/thx114/F6-Launcher/tree/a277a8389f3521ef9f603f0d903ba9944b9d86d9) 中，`OptiScalerLibrary.cs` 的 `TryReadBuild` 从 `build.json` 读取来源和版本。`Features/OptiScaler/OptiScalerPage.xaml.cs` 第 152、482–500 行按来源分组，版本下拉框显示 `version` 或 `version · assetName`。原槽 `F6/v5.3` 上覆盖 DLL 不会增加版本。新包使用独立目录和 `build.json`，同名预设在 `OptiScaler/presets/`，来源过滤为 `F6`。`OptiScalerPresets.cs` 第 435 行起优先使用已有游戏 profile，命名选择另按游戏与构建存储。仅放置 INI 文件不会自动选中并应用。

**内置 MI 有版本限制。** `Features/GameLauncher/F6ModSource.cs` 第 13、21–30、75 行和 `Features/Plugins/GameNrRuntimeService.cs` 第 88–94 行将自动准备内置 MI 的构建固定为 `F6/v5.3`。本次新 ID 可进行 F6 扫描，`IsActive` 返回 false。配对 ASI 与 Launcher 内置 MI 预置流程是两件事。`OverlayManifest.cs` 第 177–205 行也只允许完整的 `F6/v5.3` 核心包声明 `requiresBundledMi`。本包不声明该能力，不替换旧 MI。若实际环境要求该流程，须由 Launcher 维护者为新 ID 增加兼容支持并在原机验证，现阶段不能宣称 MI 行为一致。

## 空引用定位和修复建议

`Features/Plugins/GlobalPluginPage.xaml.cs` 第 64 行的 `_names` 初始为 null。`LoadPageAsync` 第 225–241 行异步读取名称表。常规选项卡入口第 1898 行有判空，覆盖包安装后的第 3487–3490 行会强制刷新。第 1933 行调用 `ApplySavedNames`，第 3754 行直接访问 `_names.GetName`。在名称表尚未就绪的状态下，原版方法可复现通知中的异常。未取得验收方现场完整日志和当时页面对象，无法将该路径认定为现场唯一原因。

[独立 Launcher 修复建议](../tools/hdr/launcher/GlobalPluginPage-1.5.0.patch) 在刷新时补齐名称表并尊重页面取消信号。针对上述源码提交已通过 `git apply --check`。该修改未并入 Launcher 发行二进制，覆盖包也不会替换 Launcher。修复版需另行构建，并验证首次拖入、页面切换、重复导入和已有自定义名称。等待目录加载完成只能减少触发机会。

## 原版组件隔离测试

使用 Windows x64、PowerShell 7.6 和 [Launcher 1.5.0 便携 ZIP](https://github.com/thx114/F6-Launcher/releases/tag/v1.5.0)，便携包 SHA-256 为 `6C8B5B804839FDF7CFB1DA76D17CE678B3CD2A61076932B2D806ACBEF59542E1`。`$portable` 指向该 ZIP，覆盖包旁保留同名 `.sha256`。

```powershell
pwsh -NoProfile -NonInteractive -File tools/hdr/launcher/Test-Launcher.ps1 -Portable $portable -Overlay build/launcher/public.zip
pwsh -NoProfile -NonInteractive -File tools/hdr/launcher/Test-Launcher.ps1 -Portable $portable -Overlay build/launcher/internal.zip -Internal
```

结果保存在 `build/launcher/test-<GUID>/results.json`。脚本使用原版 `F6Launcher.dll` 和 `HoYoShadeHub.Extensions.dll`，在独立进程中检查以下条件。

| 阶段 | 检查内容 |
|---|---|
| Import | 新便携目录、实际安装器识别 Overlay、安装后逐项哈希、未改变构建选择 |
| Control | 单独构造名称表未初始化的页面对象，原版方法按预期抛出指定异常。此项只验证故障条件 |
| Select | 原版目录快照、名称表加载、版本及预设可见、游戏选择、应用及写入 |
| Restart | 新进程读取选择，完成配置激活、DLL 解析、配置保存，记录 MI 与 F6 扫描状态 |
| Rollback | 清除测试选择，调用原版删除方法移除测试构建与预设，清理本轮生成的元数据 |
| CheckRollback | 再次从新进程检查构建、选择、预设和缓存均已退出 |

该测试调用 Launcher 发行版组件，不启动 WinUI 或游戏，不加载测试包中的 DLL 或 ASI。另外创建一个独立接收目录，用不可执行的文本标记模拟独立 NR 文件选择，核对缓存的 DLL / ASI 绑定、资源复制及重启时保留已有 HDR 配置。该分支不执行任何 NR 模型。`Control` 的预期异常、名称表初始化后的正例和成品 WinUI 零异常验收应分别记录。正式报告须核对 `overlaySha256` 与待交付包完全一致，另附拖放、实际重启、启动、退出、回滚以及原机版本和图像性能证据。
