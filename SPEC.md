# UniTodo 产品规格与 Windows 交接

## 产品目标

UniTodo 是自用的、以 Vim 为主要交互方式的离线 Todo。支持 Ubuntu、Windows、Android 和 CLI。核心场景是在桌面置顶窗里快速记录和勾选任务、在手机桌面处理待办，以及把任务列表一键复制为 Markdown。单用户通过一台 HTTPS 同步服务连接自己的设备。

## 功能与交互

- 创建、编辑、完成、恢复、删除和撤销。任务有标题、可选备注和标签，支持手工排序、搜索和完成状态过滤。
- 编辑立即写本地 SQLite，编辑与同步队列处于同一事务。桌面在窗口可见时定期同步，获得焦点及完成编辑时尝试同步。命令行通过 `todo sync` 主动同步。
- 桌面有完整窗口、透明置顶浮窗和快速录入。浮窗顶部可拖动，正常点击标题可选中任务，复选框和 `Enter` 切换完成状态。全局快捷键呼出浮窗或快速录入，回车提交录入，Esc 取消。用 `:prefs` 调整透明度、登录自启动和全局唤起键。
- Vim 键位包括 `j/k`、`gg/G`、`Ctrl+d/u`、`a`、`e`、`o/O`、`d`、`Enter`、`u`、`J/K`、`yy`、`p`、`V`、`/`、`n/N`、`R` 和命令模式。桌面和 TUI 共用键位和选择逻辑。`Space` 是 Leader，`<Space>y` 复制 Markdown，`<Space>p` 从剪贴板导入。`V` 进入 Visual Line 整行选择。`L/H` 循环切换完成状态过滤。
- `todo copy` 和 `:yank all` 复制全部任务的 Markdown checkbox 列表，`vag` 和 `<Space>vag` 复制当前视图中的任务。Markdown 导入导出交换标题和完成状态。桌面用 `:import text` 粘贴和编辑待导入的 Markdown，完整的任务数据可用 SQLite 备份。
- Android 采用原生 Kotlin、XML Views 和 RemoteViews。主界面底部设有 Pending、All、Done 和新增入口，顶部显示同步状态。点标题编辑，向右滑切换完成状态，向左滑删除且可撤销。按住右侧把手拖动排序，松手后将新顺序保存并同步。小组件支持横向和纵向调整尺寸、点左侧复选框完成、刷新和新增。小组件新增会打开完整应用的底部输入框。在 OriginOS 上，应用图标与小组件同页（或放在 Dock）可避免从应用返回桌面时的兜底缩放动画。小组件动效与快速添加的取舍见 [Android 小组件动效](docs/android-widget-animation.md)。

## 代码结构

| 路径 | 内容 |
|---|---|
| `core/` | C++20 任务模型、SQLite、同步、Markdown、Vim 键位和选择状态 |
| `cli/` | CLI11 命令行和 FTXUI 界面，平台剪贴板适配 |
| `desktop/` | 共享 Qt Widgets 界面、单实例和 Windows 全局快捷键 |
| `android/` | Android 本地数据、WorkManager、原生 Activity 和 AppWidget |
| `server/` | cpp-httplib HTTPS 服务和服务端入口 |
| `protocol/sync.md` | 跨客户端的数据结构、字段合并、分页和重试语义 |

Windows 桌面和 CLI 使用同一 C++ 核心与默认数据目录 `%LOCALAPPDATA%\UniTodo`。Qt Widgets 负责渲染，置顶使用原生窗口标志，全局快捷键使用 Win32 `RegisterHotKey`，CLI 剪贴板使用 Windows Unicode API。同步协议按字段合并，服务器用递增 revision 保证游标顺序。客户端验证 TLS 和服务端身份，凭据只写用户数据目录。

## Windows 首次验收

使用 Visual Studio 2022、Qt 6 的 MSVC x64 版本和 vcpkg。按 [README](README.md) 运行 [构建脚本](scripts/build-windows.ps1)，先验证 Release 编译、CTest 以及带 Qt 插件和 DLL 的安装包。Ubuntu 的构建结果覆盖共享代码，Windows 真机需要完成以下验收。

1. 干净环境运行 `unitodo.exe` 和 `todo.exe`。中文输入、Unicode 标题和路径、Markdown 文本以及 CLI 列表可正常使用。桌面与 CLI 同时编辑时使用同一任务库。
2. `Win+J` 呼出并聚焦半透明浮窗，注册冲突时尝试 `Win+Alt+U`。用 `Ctrl+Shift+方向键` 或拖动标题区域移动窗口。切换到 IDE 或终端后，置顶的浮窗保持在上层。切换置顶和完整窗口，核对共享窗口位置在重启后恢复，并检查不同显示缩放下的交互。
3. `Win+Alt+N` 唤出快速录入，回车只添加一次，Esc 取消。窗口隐藏后验证通知区域入口和快捷键。用 `Win+Ctrl+T` 验证 PowerToys 置顶，并检查 JetBrains 窗口聚焦时 IDE 的快捷键仍可用。
4. 测试 Vim 移动、选中范围、删除和撤销、手动排序、搜索、`yy` 和 `vag`。从剪贴板粘贴包含中文和已完成任务的 Markdown。
5. 验证 Windows 与另一端的 HTTPS 同步，包括私有 CA、断网编辑后重连、同一任务上分别改标题和勾完成、删除传播。有独立的环境变量或 `--data-dir` 可建立验收数据库。
6. 记录 CLI 启动、桌面闲置内存与 CPU，以及打包体积。参考目标为 CLI 冷启动 50 ms 内，CLI 文件 5 MB 内，桌面闲置内存 30 MB 左右。Ubuntu 实测 Qt 桌面约 52 MiB PSS。

2026-12-13 在 Windows x64、125% 显示缩放、MSVC Release 和 Qt 6.8.3 下测得以下结果。

| 指标 | 结果 |
|---|---|
| CLI 启动 | 新数据目录首次运行 `todo status` 48 ms，随后 10 次中位数 31 ms，最慢 143 ms |
| 可执行文件和打包体积 | `todo.exe` 0.86 MiB，`unitodo.exe` 0.52 MiB，ZIP 12.0 MiB，解压 27.2 MiB |
| 初始桌面空闲 | 窗口可见时总工作集 42.6 MiB、私有工作集 7.3 MiB，隐藏后相近 |
| 界面验收跑完后空闲 | 总工作集 133.6 MiB、私有工作集 62.3 MiB。独立窗口可见和隐藏各采样 10 秒，进程 CPU 时间均未增加 |

同一次验收通过了 PowerToys 置顶、CLion 聚焦时的快捷键隔离、拖动及重启后恢复位置。私有 CA、断网重试、字段合并和删除传播使用 Windows 与 Linux 独立测试库验证。Windows 客户端也已通过现有的阿里云 HTTPS 配对完成同步。

## 公共仓库与本地配对

源代码与构建脚本可以公开。配对使用独立的私有 HTTPS 地址、Token 和按需配发的 CA 证书。用用户数据目录或设备本地设置注入配对；测试和演示请使用独立数据目录。Windows 使用发布者侧的实际 Qt 和 vcpkg 安装路径。
