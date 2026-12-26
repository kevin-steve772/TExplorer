<div align="center">
    <img src="image/title.jpg" alt="Title"/>
</div>
<div align="center">
    <img src="image/icon.jpg" alt="TExplorer Logo" width="100"/>
</div>

<h1 align="center">Texplorer</h1>
<h5 align="center">文件资源管理器，在你的终端。</h5>

TExplorer 是一个使用 C++17 编写的终端文件管理器，同时支持 Linux、macOS 和 Windows。界面与操作方式参考 Windows 资源管理器，支持键盘、鼠标、标签页、地址栏导航，
以及英文、简体中文、繁体中文和梗体中文界面。

Linux 下基于 ncursesw，macOS 下使用系统 curses，Windows 下基于 PDCursesMod（宽字符 + UTF-8）。

## 功能特性

- 目录浏览、面包屑地址栏（点击空白处可直接输入路径，支持 Tab 自动补全）和右侧实时搜索框，以及后退 / 前进 / 上一级导航
- 多标签页：新建、关闭、切换，点击标签上的 × 或中键关闭；每个标签页独立保存自己的分屏布局
- 多面板分屏：每个标签页可拥有独立的分屏布局，支持上下、左右和 3 个及以上面板。将标签页拖到当前标签页某个面板的上 / 下 / 左 / 右边缘可把它并入该标签页的分屏（拖到自身标签页会复制当前面板为新分屏）；点击面板切换焦点，点击非根面板地址栏右侧的 × 或按 `Ctrl+W` 会把该面板移出分屏并恢复为独立标签页；主面板聚焦时 `Ctrl+W` 关闭整个标签页及其分屏
- 文件操作：复制、剪切、粘贴、重命名、删除、新建文件夹、查看属性
- 后台任务：批量复制、剪切、删除、还原和清空回收站不会阻塞界面，左下角任务中心可查看实时进度；搁置会话后任务会在后台继续运行
- 搁置会话：点击顶部关闭按钮左侧的 `-` 可将当前会话搁置并返回终端，下次启动先选择恢复搁置会话或新建会话
- 后台目录读取：网络位置（如 sftp）读取较慢时界面仍可操作，列表显示“正在读取目录…”
- 权限提示：无法访问没有权限的目录时会弹出提示，并建议以 sudo 权限重新启动 TExplorer
- 回收站：删除的项目移入左侧栏的回收站，可还原、永久删除或清空
- 打开文件：Linux 下普通文件使用 `nano` 编辑，Windows 下使用系统默认程序打开；可执行文件直接运行
- 多选：`Ctrl+单击` 多选、`Shift+单击` 连续选择、`Ctrl+A` 全选
- 排序：按名称、修改日期、类型、大小排序，支持升序 / 降序；点击表头也可切换
- 显示 / 隐藏隐藏文件
- 导航窗格：快速访问、主目录、根目录、回收站和常用目录
- 鼠标操作：单击选择、双击打开、右键动作菜单、滚轮滚动；悬停时高亮可交互控件
- Fluent 风格滚动条：仅显示单列滑块，悬停或拖动时加粗，拖动滑块即可滚动
- 点击标签切换、点击地址栏按钮和面包屑跳转、右上角 `-` 搁置会话、`×` 退出
- 状态栏显示项目数、选中数和磁盘可用空间，左下角任务中心按钮在后台任务运行时显示旋转指示
- 设置面板：语言、主题、高对比度、动画效果、帮助和关于；支持英文、简体中文、繁体中文、梗体中文
- 界面动画：导航窗格展开 / 收起、窗口和对话框展开 / 收起、菜单自上而下展开、新分屏挤开原面板，可在设置中关闭
- 窄终端自适应布局

## 界面布局

1. 第一行：标签页（每个标签带关闭按钮）、`+` 新建标签、右侧 `-` 搁置会话和 `×` 退出
2. 第二行：`‹` 后退、`›` 前进、`↑` 上一级、面包屑地址栏（空白处可点击输入路径）和右侧搜索框
3. 表头：名称、修改日期、类型、大小，可点击排序
4. 主体：左侧导航窗格，右侧文件列表；当前标签页分屏时隐藏导航窗格，各面板独立显示地址栏、表头和文件列表，非根面板地址栏右侧有 × 按钮（将面板恢复为标签页）
5. 底部：左侧任务中心按钮，右侧状态栏（快捷键可在 `F1` 或设置面板的“帮助”中查看）

## 宣传片
[![video](image/video.png)](https://www.bilibili.com/video/BV1ByWJ67E1z)

## 截图

主界面
![screenshot1](image/screenshot1.png)

动作菜单
![screenshot2](image/screenshot2.png)

设置
![screenshot3](image/screenshot3.png)

任务中心
![screenshot4](image/screenshot4.png)

## 构建

### Linux 依赖

- 支持 C++17 的编译器（g++ 或 clang++）
- CMake >= 3.16
- pkg-config
- ncursesw（宽字符版 ncurses）
- nano（编辑普通文件时使用）

Ubuntu / Debian：

```bash
sudo apt install build-essential cmake pkg-config libncurses-dev nano
```

较旧的 Ubuntu / Debian 可能使用：

```bash
sudo apt install libncursesw5-dev nano
```

Fedora：

```bash
sudo dnf install gcc-c++ cmake pkgconf ncurses-devel nano
```

Arch Linux：

```bash
sudo pacman -S base-devel cmake pkgconf ncurses nano
```

### macOS 依赖

- 支持 C++17 的编译器（Apple Clang）
- CMake >= 3.16
- pkg-config
- ncurses（Homebrew 版 `ncurses`/`ncursesw`）
- nano（编辑普通文件时使用）

```bash
brew install cmake pkg-config ncurses nano
```

### 编译（Linux / macOS）

推荐使用独立构建目录：

```bash
cmake -S . -B build
cmake --build build -j
```

### 编译（Windows）

Windows 构建会自动通过 CMake `FetchContent` 下载并编译
[PDCursesMod](https://github.com/Bill-Gray/PDCursesMod)，因此需要网络连接。

使用 MinGW-w64 + Ninja：

```powershell
cmake -S . -B build -G Ninja
cmake --build build
```

使用 MSVC（Visual Studio 生成器）：

```powershell
cmake -S . -B build
cmake --build build --config Release
```

### Windows 安装与卸载

PowerShell 安装脚本会从 GitHub Releases 下载适合当前系统的 `.exe`，
安装到 `%LOCALAPPDATA%\Programs\TExplorer`，并将目录加入当前用户的 `PATH`：

```powershell
.\install.ps1
```

可通过 `-Version` 指定 Release 标签、`-Asset` 指定资源名称、`-Repo` 指定仓库；
使用 `-NoPath` 可跳过修改 `PATH`。安装后新开终端即可运行 `TExplorer`。

卸载程序并移除用户 `PATH` 中的安装目录：

```powershell
.\uninstall.ps1
```

卸载默认保留回收站数据、搁置会话、任务状态和配置文件；确认要清除时使用 `.\uninstall.ps1 -PurgeData`，会删除 `%LOCALAPPDATA%\TExplorer` 中的回收站、会话、任务数据和配置文件。
自定义安装目录时，安装和卸载都可使用 `-InstallDir` 指定。

如果已经有较新的 PDCursesMod 源码（v4.5.4 tag 不能直接在子目录中使用），
可以指定本地目录，避免联网：

```powershell
cmake -S . -B build -G Ninja -DTEXPLORER_PDCURSES_SOURCE=C:\path\to\PDCursesMod
cmake --build build
```

## 运行

Linux：

```bash
./build/TExplorer [目录]
```

Windows：

```powershell
.\build\TExplorer.exe [目录]
```

不指定目录时打开当前工作目录。查看帮助：

```bash
./build/TExplorer --help
```

### 设置面板

动作菜单（`a` 或右键）中的“设置”提供一个设置面板：

- 语言：英文、简体中文、繁体中文、梗体中文（下拉框）
- 主题：深色、浅色、经典（下拉框）
  - 深色：深灰界面
  - 浅色：黑字白底
  - 经典：初代配色，黑底、青色选中、反色框架
- 高对比度：开关；启用后加粗文字，并使用更强的选中 / 悬停配色
- 动画效果：开关；启用时导航窗格、窗口 / 对话框、菜单和新分屏使用过渡动画，关闭后立即切换
- 帮助：打开快捷键说明（也可以按 `F1`）
- 关于：查看程序名称、技术栈和支持平台

设置会立即生效并写入 `config.json`。启动时也可用 `--lang` 指定语言：

```bash
./build/TExplorer --lang en [目录]
./build/TExplorer --lang zh [目录]
./build/TExplorer --lang zh_TW [目录]
./build/TExplorer --lang meme [目录]
```

也可以设置环境变量 `TEXPLORER_LANG`。设置会保存在可执行文件同目录的
`config.json`，首次运行自动创建：

```json
{
  "language": "zh",
  "theme": "dark",
  "highContrast": false,
  "animations": true
}
```

`language` 支持 `en`、`zh`、`zh_TW`、`meme`；`theme` 支持 `dark`、`light`、
`classic`；`highContrast` 和 `animations` 为布尔值，动画默认开启。启动优先级为
`--lang` > `TEXPLORER_LANG` > `config.json` > `LC_ALL` / `LC_MESSAGES` / `LANG` >
简体中文。语言、主题、高对比度和动画效果切换后立即生效，无需重启；`--help` 输出也会跟随当前语言。
如果程序目录不可写，设置仍会生效，但会提示配置保存失败。

Linux 下建议使用 UTF-8 locale，例如 `zh_CN.UTF-8` 或 `C.UTF-8`。在 tmux 中使用鼠标时，需要开启 tmux 的鼠标支持：

```tmux
set -g mouse on
```

Windows 下程序会自动将控制台切换为 UTF-8 代码页，建议使用 Windows Terminal。

## 快捷键

### 浏览与选择

| 按键 | 功能 |
| --- | --- |
| `↑` / `↓` | 上下移动光标 |
| `PgUp` / `PgDn` | 翻页 |
| `Home` / `End` | 跳到列表首 / 尾 |
| `Enter` | 打开选中项目；Linux 下文件用 `nano` 编辑，Windows 下用默认程序打开 |
| `Backspace` | 后退 |
| `Ctrl+U` | 上一级目录 |
| `Ctrl+A` | 全选 |
| 点击地址栏空白处 | 编辑路径（光标停在末尾，不全选）：`Enter` 跳转，`Esc` 取消；支持相对路径和 `~` |
| 路径编辑时 `Tab` | 自动补全路径：单一匹配直接补全，多匹配补全公共前缀并显示候选 |
| 输入时 `←` / `→` | 在地址栏或搜索框中移动光标；`Home` / `End` 跳到开头 / 末尾，`Delete` 删除光标处字符 |
| `/` 或 `Ctrl+F` | 聚焦地址栏右侧搜索框，按名称实时过滤当前目录 |
| `Esc` | 清除状态消息；搜索框聚焦或有筛选时清除搜索 |
| 直接输入字符 | 按名称前缀快速定位（连续输入有效） |

搜索框按名称做不区分 ASCII 大小写的子串过滤：`←` / `→` 移动光标，`Backspace`
删除光标前字符，`Delete` 删除光标处字符，`Enter` 打开当前匹配项；点击列表等其他区域
会退出输入但保留筛选；切换目录会清除搜索。

### 文件操作

| 按键 | 功能 |
| --- | --- |
| `a` 或右键 | 打开动作菜单（包含全部操作） |
| `Ctrl+C` | 复制 |
| `Ctrl+X` | 剪切 |
| `Ctrl+V` | 粘贴 |
| `F2` | 重命名 |
| `F4` | 查看属性 |
| `Del` | 删除（移入回收站；在回收站中为永久删除） |
| `F7` | 新建文件夹 |
| `F5` | 刷新 |

### 标签页与界面

| 按键 | 功能 |
| --- | --- |
| `Ctrl+T` | 新建标签页 |
| `Ctrl+W` | 主面板聚焦时关闭当前标签页及其分屏；分屏面板聚焦时将其恢复为独立标签页 |
| `Tab` / `Ctrl+Tab` | 下一个标签页 |
| `Shift+Tab` | 上一个标签页 |
| `Ctrl+B` | 显示 / 隐藏导航窗格 |
| `F9` | 显示 / 隐藏隐藏项目 |
| `F1` | 帮助 |
| `F10` | 退出 |

## 鼠标操作

| 操作 | 功能 |
| --- | --- |
| 单击文件 / 文件夹 | 选择 |
| 双击文件 / 文件夹 | 打开 |
| `Ctrl+单击` | 多选 |
| `Shift+单击` | 连续选择 |
| 右键 | 打开动作菜单 |
| 滚轮 | 滚动文件列表 |
| 点击标签 | 切换标签页 |
| 点击标签上的 `×` | 关闭该标签页 |
| 中键点击标签 | 关闭标签页 |
| 拖动标签到面板 | 将标签页并入当前标签页的分屏（拖到自身标签页则复制当前面板）；上 / 下 / 左 / 右决定方向，目标分屏半区显示透明着色遮罩，中心默认向下 |
| 点击另一面板 | 切换活动面板焦点 |
| 点击非根面板地址栏右侧 `×` | 将该分屏面板恢复为独立标签页 |
| 点击 `+` | 新建标签页 |
| 点击 `‹` / `›` / `↑` | 后退 / 前进 / 上一级 |
| 点击面包屑 | 跳转到对应目录 |
| 点击表头 | 切换排序字段 |
| 点击左下角任务中心 | 查看后台任务进度和结果 |
| 点击右上角 `-` | 保存并搁置当前会话，返回终端 |
| 悬停 / 点击右上角 `×` | 悬停时显示红色背景；点击退出程序 |

## 后台任务

批量文件操作由独立的后台任务进程执行，主界面保持可操作：

- 复制 / 剪切 / 粘贴、移入回收站、永久删除、还原和清空回收站会作为后台任务运行。
- 左下角任务中心按钮在任务运行时显示 `/`、`-`、`\`、`|` 旋转指示，点击打开任务中心。
- 任务中心实时显示每个任务的标题、进度、完成 / 失败状态和失败数量，可滚动查看。
- 粘贴冲突会在任务开始前确认；任务完成后文件列表自动刷新，状态栏提示结果。
- 点击 `-` 搁置会话后，后台任务进程会继续运行；普通退出（`×`、`Ctrl+Q` 或关闭最后一个标签）会等待正在运行的任务完成。
- 目录读取也在后台线程执行；网络位置卡顿时界面保持响应，列表显示加载提示。
- 快速连续切换目录时只应用最新一次读取结果，旧结果会自动丢弃。
- 目录因权限不足无法访问时会弹出提示，并建议以 sudo 权限重新启动 TExplorer。
- 新建文件夹、重命名和属性查看仍为同步操作。

## 搁置与恢复会话

- 点击顶部关闭按钮左侧的 `-` 会保存当前会话并返回终端：标签页、分屏布局、各面板路径 / 历史 / 选择 / 光标 / 滚动 / 排序、剪贴板、搜索过滤和任务记录都会保存。
- 后台任务不会随搁置而中断；重新打开终端后可继续查看任务结果。
- 下次启动时如果存在搁置会话，会先显示“搁置的会话”窗口：用 `↑` / `↓` 选择，`Enter` 恢复，`Tab` 切换按钮，`Esc` 或“新建会话”直接启动新会话；也可以用鼠标选择并点击“恢复会话”。
- 会话保存在 Linux / macOS 的 `~/.texplorer/sessions`，Windows 的 `%LOCALAPPDATA%\TExplorer\sessions`；任务状态保存在对应的 `tasks` 目录。恢复成功后对应的会话文件会被移除。

## 回收站

- 删除项目时默认移入回收站，不再直接永久删除。
- 左侧导航栏中的“回收站”入口可查看已删除项目。
- 在回收站中按 `a` 或右键打开动作菜单，可以还原、永久删除选中项目，或清空回收站。
- 回收站跨平台可用：
  - Linux：遵循 freedesktop.org Trash 规范，默认位于 `~/.local/share/Trash`（可通过 `XDG_DATA_HOME` 修改）。
  - Windows：位于 `%LOCALAPPDATA%\TExplorer\Trash`，使用相同的 `files` / `info` 结构。
- 回收站中暂不支持复制、剪切、粘贴、重命名和新建文件夹。

## 项目结构

```text
.
├── CMakeLists.txt        # CMake 构建配置（Linux: ncursesw，Windows: PDCursesMod）
├── README.md
├── AGENTS.md
├── install.sh / uninstall.sh
├── install.ps1 / uninstall.ps1
└── src
    ├── main.cpp          # 界面、事件、文件操作、后台任务
    ├── platform.h        # 平台抽象接口
    ├── platform.cpp      # Linux / macOS / Windows 平台实现
    └── i18n.h / i18n.cpp # 多语言文本表与语言检测
```

## 说明

- 删除操作默认将项目移入回收站，不再直接永久删除。
- Linux 回收站位于 `~/.local/share/Trash`（遵循 `XDG_DATA_HOME`），兼容 freedesktop.org Trash 规范。
- Windows 回收站位于 `%LOCALAPPDATA%\TExplorer\Trash`，由程序自行管理（不是系统回收站）。
- 在回收站中可还原选中项目；永久删除和清空回收站操作无法撤销。
- 回收站中暂不支持复制、剪切、粘贴、重命名和新建文件夹。
- Linux 下打开普通文件时会暂停 TUI 并调用 `nano`，退出 `nano` 后自动恢复界面；
  具有执行权限的普通文件会直接在当前终端运行。
- Windows 下使用系统默认程序（`ShellExecute`）打开文件，不会暂停 TUI。
- Windows 隐藏文件按 `FILE_ATTRIBUTE_HIDDEN` 判断，Linux 按文件名是否以 `.` 开头判断。
- Windows 左侧导航窗格会列出所有可用磁盘分区；根目录/面包屑显示为 `C:\` 形式。
- 复制 / 剪切 / 粘贴为应用内剪贴板，不调用系统剪贴板。
- 标签页共享隐藏文件显示、导航窗格等全局视图设置。
- 每个标签页各自保存路径、历史及分屏布局；切换标签页会切换整套布局，非活动标签页的分屏状态会保留。
- 将标签页拖到当前标签页某个面板上会把它并入该标签页的分屏（原标签页关闭）；拖到自身标签页则复制当前活动面板为新分屏。
- 关闭分屏面板（× 或聚焦时 `Ctrl+W`）会把它移出分屏并恢复为相邻的新标签页；关闭整个标签页（主面板聚焦时 `Ctrl+W`、点击标签 × 或中键）才会关闭该标签页的全部面板。
- 当前标签页分屏时导航窗格暂时隐藏，关闭最后一个分屏后恢复。
- 语言、主题和高对比度设置保存在可执行文件同目录的 `config.json`；启动参数支持起始目录、`--lang` 和 `--help`。
- 后台任务完成时会自动刷新当前目录；普通退出会等待仍在运行的后台任务和目录读取结束，搁置会话则让后台任务继续运行。
- 每个搁置会话文件保存整套标签页和分屏状态；恢复后可继续使用原布局，未选中的旧搁置会话会保留到被恢复或清除。
