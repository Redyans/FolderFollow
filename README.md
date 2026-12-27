# 随夹 FolderFollow 1.2.2

面向 Windows 10/11 x64 的便携托盘工具。只需复制 `dist\FolderFollow.exe`，普通权限运行即可。请先从托盘退出旧版。无需 Unity、.NET 或另外安装运行库。

## 使用

1. 打开文件对话框，保持它可见。旧式对话框中先取消已有文件选择。
2. 点击资源管理器，进入目标文件夹或选择对应标签页。
3. 鼠标进入已打开的对话框后停留约 130 毫秒，或点击、Alt+Tab 切回。核对目录后自行选择文件并确认。按住 Shift 可跳过，拖动中不触发悬停。

单击或右击托盘图标可暂停、继续、查看状态和使用说明、退出。在设置中可关闭本次运行的鼠标移入跟随。开机启动默认关闭，仅由用户选择后修改 HKCU\Software\Microsoft\Windows\CurrentVersion\Run 的 FolderFollow 值，移动程序后可修复或取消旧路径。没有配置文件、日志或遥测。命令行 `FolderFollow.exe /exit` 退出同路径实例。重复启动不会出现多个实例。本版不处理文件参数或拖放文件，路径来自资源管理器。

## 适用范围

支持能识别的系统文件对话框、经典文件框和能从“此电脑”逐级展开的文件夹树。首次打开保持默认路径。旧式文件框通过校验后的目录和其标准打开命令导航，暂用文件名控件并恢复原文本。已选文件、目录过长或不符合预期的控件结构会跳过。请在软件内确认路径。自绘窗口、权限更高的软件、虚拟位置、隐藏目录、网络目录可能无法跳转。未使用全局模拟点击、键盘输入和剪贴板。遇到悬停无效可尝试切回窗口。

当前版本 1.2.2 修复了同一 Explorer 窗口多个标签均可见时误选首个标签的问题。它优先读取 Windows UI Automation 中唯一选中的标签名，并与各 `IShellBrowser` 对应目录的 Shell 显示名进行唯一匹配。UI Automation 不可用时才使用明确的焦点标签。若标签名重复、无法映射或 UI Automation 明确报告歧义，状态显示“当前标签页暂不可用”，避免悄悄沿用旧目录。目录 PIDL 仍在每次导航时实时读取。此前版本的鼠标合并、目录缓存、重复目录跳过、文件夹树节点缓存和后台 STA 空闲回收继续保留。

## 工程与验证

独立工具，无公共模块或第三方包，无需依赖锁文件。src/FolderFollow.cpp 负责托盘、前台事件、原始鼠标输入和后台任务，Navigation.cpp 处理 Shell COM、窗口识别与定位，FolderTree.inl 处理隔离的文件夹树缓存，Startup.cpp 管理登录启动，图标编入资源。使用 VS 2022 Build Tools、MSVC 14.44.35207、Windows SDK 10.0.26100.0 和 C++17。运行 `build.cmd build` 只构建，`build.cmd` 构建并发布到 dist。已有实例运行时发布到 build 下的 pending 目录。

在 x64 开发者命令提示符中执行以下检查。ClassicTest 只打开本地测试框，最后取消。Smoke.ps1 在无实例时验证单实例和正常退出。

```bat
cl /std:c++17 /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Fobuild\ tests\ClassicTest.cpp /Febuild\ClassicTest.exe user32.lib ole32.lib oleaut32.lib shell32.lib uuid.lib oleacc.lib comdlg32.lib
build\ClassicTest.exe
build\ClassicTest.exe m
build\ClassicTest.exe s
cl /std:c++17 /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Fobuild\ tests\HoverTest.cpp src\Startup.cpp /Febuild\HoverTest.exe /link /SUBSYSTEM:CONSOLE user32.lib shell32.lib advapi32.lib ole32.lib
build\HoverTest.exe
cl /std:c++17 /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Fobuild\ tests\StartupTest.cpp /Febuild\StartupTest.exe
build\StartupTest.exe
cl /std:c++17 /permissive- /W4 /WX /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX tests\ExplorerTabSelectionTest.cpp /Febuild\ExplorerTabSelectionTest.exe /link /SUBSYSTEM:CONSOLE user32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib oleacc.lib uuid.lib shlwapi.lib uiautomationcore.lib
build\ExplorerTabSelectionTest.exe
cl /std:c++17 /permissive- /W4 /WX /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX tests\NavigationReadTest.cpp /Febuild\NavigationReadTest.exe /link /SUBSYSTEM:CONSOLE user32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib oleacc.lib uuid.lib shlwapi.lib uiautomationcore.lib
build\NavigationReadTest.exe
powershell -NoProfile -File tests\Smoke.ps1
```

本机发布版的详细测量结果和 SHA-256 见下方 1.2.2 版本记录。1.2.0 和 1.2.1 的 smoke 记录仅作为旧版基线，不能代表当前文件。

未验证 3ds Max 2024 实际导入框及真实鼠标悬停的端到端跳转、FileGee 与 ChatGPT 对话框的现场全流程、不同 DPI 和多显示器、高回报率鼠标、大目录耗时与峰值、物理断网、权限受限目录和真实登录启动。只读 UI Automation 探针已观察到 Explorer 在 `dist` 与“共享包体”标签间切换时选中项同步变化。自绘 Explorer、UI Automation 不提供唯一选中项、同名标签或 Shell 显示名与标签名不一致时，会安全返回“当前标签页暂不可用”。

## 版本记录

### 1.2.2 · 2026-12-27

- 修复 UI Automation 标签名无法映射到 Shell 目录时回退到错误标签的问题。
- UI Automation 选中项、重名标签和无法确定的状态均安全拒绝。只有确认的单标签或明确焦点标签才允许读取目录。
- 发布版更新为 1.2.2。兼容性和配置格式无变化，仍为 Windows 10/11 x64 单文件便携 EXE。
- 新增回归覆盖标签名不匹配、重名、歧义和单标签回退门槛。
- 全新构建后通过标签选择测试、HoverTest、91 项启动设置模拟。发布目录及中文空格便携副本的单实例和 `/exit` 检查通过。
- 经典打开、多选和保存框测试曾通过。最后一次无人值守重跑未能激活测试对话框（`active=0`），本版本的实际文件框端到端结果待桌面前台复测。
- 只读 UI Automation 探针观察到 Explorer 在 `dist` 和“共享包体”标签间切换时选中项同步变化。3ds Max 2024 文件导入框的端到端自动跳转仍未验证。
- 兼容性和配置无变化。无需迁移设置。升级时退出旧版，再运行本版。
- EXE 内两个图标组均含 16、20、24、32、40、48、64、128、256 像素图层，并已通过资源提取检查。256 像素图层由现有 128 像素图层高质量放大，未单独绘制更高分辨率细节。
- smoke 测试中启动到输入空闲约 163.94–200.22ms，空闲 2 秒 CPU 增量为 0ms，私有内存 2.25–2.38MiB，工作集 16.15–16.20MiB，峰值工作集 16.29–16.45MiB。结果来自当次本机运行，未清磁盘缓存。
- 发布文件大小 364032 字节，SHA-256 为 `EF6EE94639FE52862E5B3A15A8BD03C24C2620427865034B162613960CB18890`，代码未签名。

### 1.2.1 · 2026-12-24

- 修复同一资源管理器窗口多标签都可见时因候选同分而总取第一个目录的问题。
- 多标签时读取 UI Automation 的唯一选中 TabItem 名称，并与 Shell 目录显示名作唯一匹配。焦点标签作为 UI Automation 不可用时的回退。
- 对重名或无法映射的标签返回明确状态，避免文件对话框继续停在旧目录。
- 新增托盘“关于”，显示产品名称和版本。
- 兼容性和配置无变化。继续使用 Windows 10/11 x64、普通权限和单文件便携 EXE。没有新增配置或外部依赖。
- 验证了标签候选解析的唯一匹配、焦点回退和歧义拒绝测试。完整的 3ds Max / FileGee 文件对话框现场跳转仍未验证。
- 升级时退出旧版并启动 1.2.1。开机启动默认状态和其既有注册表值不变。

### 1.2.0 · 2026-12-23

- 加入鼠标移动 16ms 合并、130ms 悬停确认、后台 STA 线程 15 秒空闲回收、Explorer 路径缓存、目标目录去重和有限文件夹树节点缓存。
- 修复后台 Explorer ShellView 可见性状态被误当成无效路径的问题。
- 多标签并列候选仍会保留首个 ShellWindows 项，此行为在 1.2.1 修复。
- 增加经典打开和多选、悬停模拟、启动项模拟、单实例和中文空格便携副本测试。

## 源码目录

```text
FolderFollow\
├─ src\
│  ├─ FolderFollow.cpp       托盘窗口、前台事件、鼠标输入、悬停计时、后台线程
│  ├─ Navigation.cpp         Explorer 路径读取、对话框识别和导航编排
│  ├─ Navigation.h           Result、Transfer 和导航公共接口
│  ├─ FolderTree.inl         文件夹树定位和按控件隔离的节点缓存
│  ├─ Startup.cpp/.h         HKCU 开机启动读写
│  ├─ FolderFollow.rc        图标、版本信息和中文资源
│  └─ resource.h             资源 ID。状态字符串保持 IDS_STATUS 连续编号
├─ tests\                    只读或自建窗口测试，不依赖发布 EXE
├─ assets\                   图标资源
├─ build.cmd                 x64 Release 构建和发布脚本
├─ build\                    编译中间文件和测试程序，不作为发布目录
├─ dist\FolderFollow.exe    当前可直接使用的单文件发布版
└─ README.md                 本维护文档
```

## 关键运行约定

- 主线程只处理窗口消息、托盘菜单、WinEvent 和 Raw Input。Shell COM、窗口跨进程消息和文件夹树扫描必须留在后台 STA 线程。
- `Transfer::active()` 是所有导航操作的最后安全检查。新增路径或控件操作前必须再次检查窗口、线程、前台状态、代数和修饰键。
- Explorer 路径必须从当前 `IShellBrowser` 的 `IFolderView` 实时读取。不能根据窗口标题、标签顺序或上一次路径推断当前标签。
- `FolderCache` 只缓存 COM 对象和句柄身份，命中时仍读取当前 PIDL。关闭后台线程前必须先调用 `clearNavigationCache()`，再调用 `CoUninitialize()`。
- 跨进程消息只能使用系统能够安全封送的标量消息或控件文本。禁止把 `BFFM_SETSELECTION`、自定义结构体或进程内缓冲区指针直接发给其他进程。
- 不使用全局鼠标钩子、`SendInput`、剪贴板或坐标点击。新增交互应优先使用标准窗口消息和控件接口。
- 资源字符串 `IDS_STATUS` 到 `IDS_STATUS + Result` 必须连续。新增 `Result` 时同步更新 `FolderFollow.rc`，并避免占用菜单资源 ID。

## 日常开发流程

1. 在 `G:\WinTool\FolderFollow` 修改源码，先保留用户可运行的 `dist\FolderFollow.exe`。
2. 执行 `build.cmd build`。此命令只编译，不覆盖发布版。
3. 运行 `HoverTest.exe`、`StartupTest.exe`、`ClassicTest.exe` 和 `NavigationReadTest.exe`。`ClassicTest.exe s` 仅用于观察保存框控件结构，不能把未识别的保存框当成回归通过。
4. 确认没有旧版 `FolderFollow.exe` 运行后执行 `build.cmd` 发布。若旧版正在运行，脚本会输出到 `build\pending-*`，不得手工覆盖 `dist`。
5. 从 `dist` 启动 `tests\Smoke.ps1`，记录启动时间、空闲 CPU、私有内存、工作集和单实例结果。
6. 使用 `Get-FileHash dist\FolderFollow.exe -Algorithm SHA256` 更新本文件的发布记录。用 `Get-AuthenticodeSignature` 检查签名状态，未签名时明确写入“未签名”。

## 修改检查清单

- 改动鼠标、计时器或窗口事件时，检查取消、重复消息、拖动、Shift、窗口销毁和高回报率输入。
- 改动导航时，检查单标签、多标签、标签切换、Explorer 重启、目录改变、虚拟位置、权限失败和路径末尾反斜线。
- 改动树定位时，检查树句柄、进程、父节点、辅助功能名称、节点回收和异步展开超时。缓存必须有上限，不能无限扫描。
- 改动后台线程时，检查 COM 初始化和释放顺序、线程句柄所有权、关闭窗口时的唤醒、过期任务和新任务竞争。
- 改动资源或版本时，同时更新 `src\FolderFollow.rc`、`README.md` 和最终 EXE 的 SHA-256。
- 不修改用户真实开机启动设置作为测试手段。启动项测试使用 `StartupTest.exe` 的模拟注册表。

## 发布标准

发布目录只保留 `dist\FolderFollow.exe`。它必须能复制到包含中文和空格的任意目录后启动，不依赖 `src`、`build`、其他 WinTool 工具、.NET 或开发环境。发布前至少完成冷启动、重复启动、`/exit`、中文空格路径、离线启动和关闭后台任务检查。未实际检查的系统版本、DPI、应用对话框或设备必须继续列在“未验证”中。

当前版本 1.2.2 的源代码和发布版对应关系已验证。发布版大小为 364032 字节，SHA-256 为 `EF6EE94639FE52862E5B3A15A8BD03C24C2620427865034B162613960CB18890`，代码未签名。


