# UniTodo

UniTodo 是个人 Todo 工具。Ubuntu 和 Windows 的 Qt Widgets 界面、CLI 和 FTXUI 终端界面共享 C++20 核心。Android 使用 Kotlin、原生 Views 和桌面小组件。每台设备先写本地 SQLite，连网后再提交字段变更。

## Ubuntu 日常使用

安装后，UniTodo 随 GNOME 登录静默启动。也可以从应用菜单打开 **UniTodo**。

| 窗口快捷键 | 操作 |
|---|---|
| `Super+J` | 呼出并聚焦窗口 |
| `Super+Shift+O` | 全局切换置顶 |
| `Super+Shift+A` | 快速添加 |
| `Ctrl+Shift+P` | 在窗口内切换置顶，保留原位置与大小 |
| `Ctrl+Shift+方向键` | 在任务列表中移动窗口 |
| `Ctrl+←/→` / `Ctrl+↑/↓` | 在任务列表中移动右边缘 / 底边，左上角固定 |
| `Alt+左键拖动` | 在窗口任意位置拖动，包括任务行和按钮 |
| `?` | 打开键位表，`j` / `k` 或方向键循环浏览，`gg` / `G` 跳首尾，`/` 搜索，`Esc` 关闭 |

GNOME Wayland 使用 XWayland 实现窗口置顶和位置恢复。托盘就绪后，UniTodo 会自动移除 Dock 图标，主窗口继续显示。点 `×` 收起窗口，可从托盘菜单或用 `Super+J` 唤起。窗口任意一边或一角都可以缩放；按住工具栏空白、状态栏或列表空白可以移动窗口，也可用 GNOME 的 `Super+Shift+←/→` 在屏幕之间移动窗口。内部对话框没有标题栏，按 `Esc` 关闭。

键位表里输入 `/gg`、`/V` 或 `/scroll` 可查找键位和操作说明。输入时会预览匹配，按 `Enter` 确认，`n` / `N` 切换匹配。选中命令后再按 `Enter` 可以执行。

终端中直接运行 `todo` 显示待办，运行 `todo tui` 打开 Vim 终端界面。

| 按键 | 操作 |
|---|---|
| `↑` / `↓` 或 `k` / `j`，`gg` / `G`，`Ctrl+d` / `Ctrl+u` | 选择任务、跳到首尾和翻半页 |
| `a`，`o` / `O`，`e` / `E` | 在末尾、当前项下方或上方新建，编辑标题或打开桌面任务详情 |
| `Enter`，`d`，`u`，`J` / `K` | 切换完成、删除、撤销、移动排序 |
| `L` / `H` | 在 Pending、All、Done 之间正向或反向切换 |
| `V`（`Shift+v`），`yy` 或 `<Space>y`，`p` 或 `<Space>p` | 进入 Visual Line 整行选择、复制 Markdown、从剪贴板导入 |
| `/`，`n` / `N`，`Esc` | 搜索、跳转匹配、退出当前模式或清除搜索 |
| `R`（`Shift+r`） | 立即同步 |

进入 Insert 后可直接输入标题，按 `Enter` 保存，按 `Esc` 取消并返回 Normal。

`Space` 是 Leader。`vag` 或 `<Space>vag` 按当前顺序复制列表中的任务，遵循 Pending、All、Done 以及标签和搜索筛选。在 Visual Line 中用 `y` 或 `<Space>y` 复制选中的任务，`d` 删除，`Enter` 切换完成状态，`Esc` 退出整行选择。

点击桌面同步图标也可立即同步，悬停查看状态。`:w` 和 `:sync` 同样可触发同步，`:q` 隐藏窗口或退出终端界面，`:yank all` 复制所有任务。用 `:filter all`、`:filter pending`、`:filter completed` 切换过滤，用 `:sort manual`、`:sort created` 或 `:sort title` 切换排序，用 `:tag research` 筛标签。桌面端用 `:pin` 开启置顶，`:nopin` 关闭置顶。`:opacity 0.8` 调整浮窗透明度，`:details` 编辑备注和标签，`:settings` 打开同步设置，`:import` 导入 Markdown 文件，`:import text` 粘贴或编辑 Markdown 后导入，`:backup` 备份，`:quit` 退出进程。

命令支持唯一前缀，例如 `:fil all` 或桌面端的 `:det`。完整命令优先。如果前缀匹配多个命令，会列出候选。在 `:` 模式按 `Tab` / `Shift+Tab` 循环补全命令名。桌面的 `?` 列出命令及参数，长分组可以用 `Enter` 展开或折叠。

桌面端用 `:prefs` 调整 `0%–50%` 的背景透明度、登录自启动和全局唤起键。用 `j/k` 或上下方向键选项，`h/l` 或左右方向键调透明度。`Enter` 切换自启动或开始录入组合键，`Esc` 退出录入或取消修改，`Ctrl+Enter` 保存。`R` 或 **Reset** 恢复初始值，Ubuntu 默认为 `11%` 透明度、登录自启和 `Super+J`。保存后新唤起键立即注册，冲突时保留原组合。`:settings` 单独管理服务地址、Token 和证书。`E` 打开任务详情并聚焦备注，`Ctrl+Enter` 保存。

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

Ubuntu 依赖 CMake、C++20 编译器、SQLite 和 libcurl 开发文件、Qt 6 Widgets 和 Qt D-Bus、XCB 开发文件（`libxcb1-dev`），以及用于 CLI 剪贴板的 `wl-clipboard` 或 `xclip`。构建 `todod` 的 TLS 支持还需要 OpenSSL 3 开发文件。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./scripts/install-linux.sh build
```

用 `:prefs` 更改 GNOME 全局唤起键。也可以用系统键盘设置，或运行 `scripts/linux-shortcuts.py ~/.local/bin/unitodo --focus '<Super>j' --quick '<Super><Shift>a' --pin '<Super><Shift>o'`。重新安装会保留已有的快捷键和登录自启动选择。Ubuntu 默认登录自启动，开启时直接显示任务窗口。

Windows 使用 Visual Studio 2022 的 C++ 桌面构建工具、Qt 6 的 MSVC x64 安装和 vcpkg。在 Windows PowerShell 中执行 `.\scripts\build-windows.ps1 -QtPrefix C:\Qt\6.8.3\msvc2022_64 -VcpkgRoot C:\vcpkg`，将路径替换为实际的安装路径。构建输出在 `build-windows/package/bin`。

仓库位于 WSL 时，可用 `rsync` 将构建源码同步到 Windows 盘，然后调用同一个 PowerShell 脚本。输出在构建目录的 `source/build-windows/package/bin`。

```sh
./scripts/build-windows.sh /mnt/c/UniTodoBuild /mnt/c/Qt/6.8.3/msvc2022_64 /mnt/c/vcpkg
```

Windows 包可以解压后直接运行，保留同级的 `bin` 和 `plugins` 目录即可。任务和同步设置默认保存在 `%LOCALAPPDATA%\UniTodo`，桌面偏好保存在当前用户的 Qt 设置里。移动解压目录后，可以在 `:prefs` 里关闭并重新开启登录自启动来更新快捷方式路径。

运行 `unitodo.exe` 后，默认用 `Win+J` 呼出并聚焦窗口，发生注册冲突时尝试 `Win+Alt+U`。用 `Win+Alt+N` 快速添加，`Ctrl+Shift+方向键` 在任务列表中移动窗口。

用 `:prefs` 更改唤起键、透明度和登录自启动。Windows 默认关闭登录自启动。勾选并保存后，UniTodo 在当前用户的 `shell:startup` 中创建 `UniTodo.lnk`，登录后用 `--show` 打开任务窗口并沿用已保存的置顶状态。有通知区域时，主窗口显示时也只保留托盘图标。托盘提示和键位表显示实际可用的组合。快速添加的字母可在 `HKCU\Software\UniTodo\UniTodo` 的 `quickKey` 字符串值中修改。UniTodo 窗口内的置顶键是 `Ctrl+Shift+P`，PowerToys 置顶使用 `Win+Ctrl+T`。

Android 最低支持 Android 12。构建用 JDK 17 或 21、Android SDK Platform 35 和 Build Tools 35.0.0。在 `android/` 中运行 `./gradlew :app:assembleDebug`。连线后可运行 `scripts/install-android.sh`。

从底部切换 **Pending**、**All** 和 **Done**，点右下角 **+ Add** 新增。点任务标题编辑或复制 Markdown，点复选框或向右滑切换完成状态，向左滑删除后可以撤销。按住右侧把手拖动任务，松手后保存排序。点顶部同步状态可以立即同步。

在应用菜单选 **Add home widget**，也可以通过启动器的组件选择器添加。小组件可横向和纵向拉伸。点任务左侧的复选框标记完成，顶部按钮用于刷新和新增。新增会打开完整应用的底部输入框。在 OriginOS 上，请把 UniTodo 应用图标放在与小组件同一页桌面，或放入 Dock；否则从应用返回桌面时可能播放整页缩放的兜底动画。在 Android 菜单中选择 **Import Markdown text** 可输入或主动粘贴 Markdown 任务，预览并编辑后再点 **Import**。**Import Markdown file** 独立保留。Android 在前台定期触发同步，后台通过 WorkManager 调度。小组件动效和快速添加的取舍见 [Android 小组件动效](docs/android-widget-animation.md)。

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
