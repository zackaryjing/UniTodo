# UniTodo

UniTodo 是个人 Todo 工具。Ubuntu 和 Windows 的 Qt Widgets 界面、CLI 和 FTXUI 终端界面共享 C++20 核心。Android 使用 Kotlin、原生 Views 和桌面小组件。每台设备先写本地 SQLite，连网后再提交字段变更。

## Ubuntu 日常使用

从应用菜单打开 **UniTodo**。GNOME 默认用 `Super+Shift+T` 显示或隐藏半透明浮窗，用 `Super+Shift+A` 快速添加。按 Enter 保存快速添加的任务，按 Esc 取消。拖动浮窗顶部可以移动窗口。顶部的窗口按钮和 `:pin` 在完整窗口与浮窗之间切换。当前 GNOME Wayland 环境通过 XWayland 实现窗口置顶与透明。

终端中直接运行 `todo` 显示待办，运行 `todo tui` 打开 Vim 终端界面。

| 按键 | 操作 |
|---|---|
| `j` / `k`，`gg` / `G`，`Ctrl+d` / `Ctrl+u` | 上下移动、跳到首尾和翻半页 |
| `a`，`o` / `O`，`i` | 在末尾、当前项下方或上方新建，编辑标题 |
| `x`，`dd`，`u`，`J` / `K` | 切换完成、删除、撤销、移动排序 |
| `v`，`yy`，`p` | 选中范围、复制 Markdown、从剪贴板导入 |
| `/`，`n` / `N`，`Esc` | 搜索、跳转匹配、退出当前模式或清除搜索 |

`:w` 和 `:sync` 主动同步，`:q` 隐藏窗口或退出终端界面，`:yank all` 复制所有任务。用 `:filter all`、`:filter pending`、`:filter completed` 切换过滤，用 `:sort manual`、`:sort created` 或 `:sort title` 切换排序，用 `:tag research` 筛标签。在桌面用 `:opacity 0.8` 调整浮窗透明度，完整的备注和标签可以通过菜单里的 **Edit details** 编辑。

```sh
todo add '跑完模型实验' --tag research
todo list --all
todo done 1
todo search '模型' --all
todo copy
todo export --md
todo import tasks.md
todo backup tasks-backup.sqlite3
todo status
```

普通列表的序号按该列表计算。带序号的编辑、删除和标记操作默认用待办列表，带 `--all` 时用全部任务列表。CLI 也接受 UUID 或唯一前缀。Markdown 交换标题和完成状态。SQLite 备份包含备注、标签、排序、待同步队列和撤销记录。Linux 默认使用 `~/.local/share/unitodo`，Windows 默认使用 `%LOCALAPPDATA%\UniTodo`。用 `UNITODO_HOME` 或 `--data-dir` 可以创建独立数据目录。

## 构建与安装

Ubuntu 依赖 CMake、C++20 编译器、SQLite 和 libcurl 开发文件、Qt 6 Widgets，以及用于 CLI 剪贴板的 `wl-clipboard` 或 `xclip`。构建 `todod` 的 TLS 支持还需要 OpenSSL 3 开发文件。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./scripts/install-linux.sh build
```

要更改 GNOME 快捷键，可用系统键盘设置，或运行 `scripts/linux-shortcuts.py ~/.local/bin/unitodo --toggle '<Super><Shift>t' --quick '<Super><Shift>a'`。安装时可用 `UNITODO_SKIP_SHORTCUTS=1` 保留手动配置。

Windows 使用 Visual Studio 2022 的 C++ 桌面构建工具、Qt 6 的 MSVC x64 安装和 vcpkg。执行 `scripts/build-windows.ps1 -QtPrefix C:\Qt\6.8.3\msvc2022_64 -VcpkgRoot C:\vcpkg`，使用实际的安装路径。构建输出在 `build-windows/package/bin`。运行 `unitodo.exe` 后可用 `Win+Shift+T` 和 `Win+Shift+A` 唤出浮窗或快速添加。用 `unitodo.exe --background` 启动通知区域入口。全局快捷键的字母可在 `HKCU\Software\UniTodo\UniTodo` 的 `toggleKey` 与 `quickKey` 字符串值中修改。

Android 最低支持 Android 12。构建用 JDK 17 或 21、Android SDK Platform 35 和 Build Tools 35.0.0。在 `android/` 中运行 `./gradlew :app:assembleDebug`。连线后可运行 `scripts/install-android.sh`。在应用菜单中选 **Add home widget**，也可以通过启动器的组件选择器添加。小组件可横向和纵向拉伸。点任务左侧的复选框标记完成，顶部按钮用于刷新和新增；新增会打开完整应用，在任务列表上方显示输入框。在 OriginOS 上，请把 UniTodo 应用图标放在与小组件同一页桌面，或放入 Dock；否则从应用返回桌面时可能播放整页缩放的兜底动画。Android 在前台定期触发同步，后台通过 WorkManager 调度。小组件动效和快速添加的取舍见 [Android 小组件动效](docs/android-widget-animation.md)。

## 同步

`scripts/deploy.sh aliyun` 将服务编译并部署到 SSH 别名对应的服务器，使用独立的用户级 systemd 服务与 SQLite 数据库。需要 C++20 编译器、CMake 3.22、OpenSSL 3 开发文件及已启用 linger 的用户会话。可用第二和第三个参数分别指定 HTTPS 主机名和端口。默认 TCP 8443 需要能从设备网络访问。脚本在本地用户状态目录下保存用于配对的 URL、Token 和私有 CA。私有 CA 只配置在 UniTodo 中。

```sh
pairing="${XDG_STATE_HOME:-$HOME/.local/state}/unitodo-deploy/aliyun"
todo config set "$(cat "$pairing/url")" --ca "$pairing/ca.pem" --token-stdin < "$pairing/token"
todo sync
```

桌面也可通过 **Sync settings** 配对。在 Android 中可导入同一配置格式的 JSON，字段为 `url`、`token` 和 `ca`，其中 `ca` 为可选的 PEM 文本。用公开信任的 HTTPS 证书时，可在 Android 的 **Sync settings** 中输入地址和 Token。配对文件含 Token，适合在自己的设备之间私下传递。

[产品规格与 Windows 交接](SPEC.md)说明了要在 Windows 真机完成的验收。

[同步协议](protocol/sync.md)记录了断线重试、同步游标和合并规则。
