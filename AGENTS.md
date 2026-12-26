# AGENTS.md

本文件面向参与本仓库开发的 Agent。先读本文件，再按需阅读 `README.md` 和源码。

## 项目概述

TExplorer 是一个 C++17 终端文件管理器，界面和操作方式参考 Windows 资源管理器。
支持目录浏览、标签页、每标签独立的多面板分屏（上下 / 左右 / 3 个及以上）、面包屑导航、文件操作、后台任务、回收站、
鼠标操作、排序、隐藏文件、多语言界面、窄终端自适应布局，以及 Linux / macOS / Windows 平台。

- Linux：ncursesw
- macOS：系统 curses
- Windows：PDCursesMod（宽字符 + UTF-8，通过 CMake FetchContent 获取）

## 依赖检查

不要假设依赖已经安装。开始构建前先自行检查当前环境，不要仅根据文档推断。

Linux / macOS：

```bash
cmake --version
c++ --version
pkg-config --version
pkg-config --exists ncursesw && echo "ncursesw found"
```

Windows：

```powershell
cmake --version
where.exe cl
where.exe g++
where.exe ninja
```

平台依赖：

- 所有平台：C++17 编译器、CMake >= 3.16
- Linux：ncursesw；pkg-config 可选，找不到时 CMake 会回退到 `find_package(Curses)`
- macOS：系统 curses；pkg-config 可选
- Windows：MinGW-w64 或 MSVC；首次构建需要网络下载 PDCursesMod
- Linux 普通文件编辑：`nano`
- 安装脚本：`bash`、`curl`；`install.sh` 还需要 `jq` 或 `python3`

如果依赖缺失，先说明缺少什么，再决定是否安装；不要静默修改系统环境。

## 目录结构

```text
.
├── CMakeLists.txt
├── README.md
├── AGENTS.md
├── install.sh
├── uninstall.sh
├── install.ps1
├── uninstall.ps1
└── src
    ├── main.cpp
    ├── platform.h
    ├── platform.cpp
    ├── i18n.h
    └── i18n.cpp
```

- `src/main.cpp`：UI、事件循环、布局、绘制、鼠标、标签页、分屏、文件操作、对话框。
- `src/platform.h`：平台抽象接口。
- `src/platform.cpp`：Linux / macOS / Windows 平台实现。
- `src/i18n.h` / `src/i18n.cpp`：多语言枚举、文本表、语言检测与格式化。
- `CMakeLists.txt`：跨平台构建配置。
- `README.md`：面向用户的文档；行为变化时同步更新。
- `install.sh` / `uninstall.sh`：Linux 安装与卸载。
- `install.ps1` / `uninstall.ps1`：Windows 安装与卸载。

## 架构要点

### App 类

`App` 定义在 `src/main.cpp`，核心成员和方法：

- 状态：`current`、`allEntries`、`entries`、`selected`、`cursor`、`scroll`、`tabs`、`panes`、
  `paneRoot`、`activePane`、`paneCount`、`splitShown`、`clipboard`、`searchQuery`、`searchEditing`、
  `pathInput`、`pathEditing`。
- 视图与标签：`ViewState` 保存单个面板的路径、历史、选择、光标、滚动和排序；`PaneState` 保存
  一个面板的 `view`、目录缓存、加载状态和布局矩形；`Workspace` 保存一个标签页的 `PaneNode`
  二叉树、`panes`、`activePane` 和 `paneCount`；`TabState` 继承 `ViewState`（根面板视图镜像），
  并通过 `saved` 保存非活动标签页的整套 `Workspace`。
- 分屏：`PaneNode` 组成二叉树布局（`splitX` 区分左右 / 上下，`ratio` 为分割比例，叶子保存面板 id）；
  每个标签页有独立分屏布局。活动标签页的 workspace 使用全局 `paneRoot` / `panes` /
  `activePane` / `paneCount` 与主状态，非活动标签页保存在 `tabs[i].saved`。根面板固定为 id 0，
  其余面板 id 均大于 0；切换标签通过 `saveActiveTabWorkspace()` / `loadTabWorkspace()`，
  切面板通过 `activatePane()`，增删分屏通过 `openSplitFromTab()` / `closePane()`，
  树操作通过 `splitPaneLeaf()` / `attachPaneTreeAt()` / `removePaneLeaf()`。
- 后台任务：`taskManager`、`spinnerFrame`、`notifiedTasks` 保存任务队列、旋转帧和已通知结果。
- 目录读取：`dirLoader`、`dirGeneration`、`dirLoading` 保存活动面板的异步读取器、
  结果代次和加载状态。
- 标签页：`saveActivePane()` 把活动面板状态写回 `panes[activePane]`；活动标签页的根面板视图
  同时镜像到 `tabs[activeTab]` 与 `panes[0].view`。切换标签页会保存整套 workspace、加载目标
  标签页的 workspace，并始终保留每个标签页自己的分屏布局；新建/关闭标签不再要求先激活根面板。
- 分屏：支持上下、左右和任意数量面板；将标签拖到当前标签页某个面板的上 / 下 / 左 / 右边缘会
  通过 `dropDirFor()` 计算方向并调用 `openSplitFromTab()`：来源是其他标签页时，把来源标签页的
  整套 workspace 重映射面板 id 后作为子树并入目标面板，并从标签栏移除来源标签页；来源是当前
  标签页时，复制当前活动面板的视图为新面板并切分目标面板（标签页保留）。拖到面板中心默认向下。
  分屏时隐藏导航窗格；非根面板有静态路径栏或活动地址栏以及右侧关闭按钮 `×`。
  非根面板聚焦时 `Ctrl+W` 调用 `closePane(activePane)`：将该面板移出分屏并恢复为紧跟源标签页的
  独立标签页（不是销毁）；根面板聚焦时关闭当前标签页及其全部面板。标签页在正常运行期间至少
  保留一个；关闭最后一个标签页时退出程序。
- 布局：`computeLayout()` 调用 `layoutPaneTree()` 计算工具栏、各面板矩形、活动面板地址栏 / 表头 /
  列表、侧边栏、状态栏和任务中心按钮的矩形；面板区域为 `y=1..H-2`，活动非根面板为右侧 `×` 预留
  3 列（`addrW`），非根面板的 `closeRect` 位于其顶部地址栏行右侧。
- 绘制：`draw()` 调用 `drawTabs()`；单面板调用 `drawAddress()`、`drawSidebar()`、`drawList()`、
  `drawScrollbar()`，多面板遍历所有面板（非活动面板用 `drawInactiveAddress()`、`drawPaneList()`、
  `drawPaneScrollbar()`），再调用 `drawSplitClose()`、`drawDropPreview()`、`drawStatus()`
  和 `drawDragHint()`。`drawDropPreview()` 在目标分屏半区绘制着色透明遮罩，`drawDragHint()` 在拖动
  标签进入面板区域时显示提示。`drawAddress()` 调用 `drawSearchBox()` 绘制活动地址栏右侧搜索框；
  `drawStatus()` 负责左下角任务中心按钮和旋转指示；路径编辑时地址栏改为显示 `pathInput`。
- 鼠标：`handleMouse()` 处理点击、双击、右键、滚轮、悬停、滚动条拖动、任务中心按钮、标签拖拽、
  非根面板关闭按钮和非活动面板焦点切换。标签按下先记录拖动候选，释放时未移动才切换标签；
  移动后释放到某个面板上则按 `dropDirFor()` 调用 `openSplitFromTab()` 并关闭原标签；
  不要按下标签立即切换，否则拖拽会被误判。悬停在非根面板关闭按钮的签名使用 `95000 + paneId`，
  并需在 `hoverSignature()` 中同步。点击非活动面板时首次点击只切换焦点，不选择项目。
- 键盘：`processKey()` 处理功能键，`processChar()` 处理普通字符和快捷键；搜索框聚焦时
  `/` 与 `Ctrl+F` 进入编辑，输入经 `applySearchFilter()` 过滤列表，`searchCursor` /
  `pathCursor` 记录 UTF-8 字节位置，`←` / `→` / `Home` / `End` 移动光标，`Backspace` /
  `Delete` 按光标删除；`Esc` 清除筛选，`Enter` 打开当前匹配项。
- 操作：`navigate()`、`openCurrent()`、`copySel()`、`paste()`、`deleteSelection()`、
  `moveToTrash()`、`restoreSelection()` 等。
- 对话框：`showDialog()`、`inputDialog()`、`popupMenu()`，各自是独立窗口和事件循环。
- 设置：`showSettings()` 提供语言 / 主题下拉框、高对比度开关以及帮助 / 关于入口；`applyTheme()`
  应用配色，`saveSettings()` 写回 `config.json`。
- 多语言：切换语言后调用 `rebuildQuickItems()` 重建侧边栏；文本统一通过
  `i18n::tr()` / `i18n::tf()` 获取。

### 后台任务

`TaskManager`、`TaskInfo`、`TaskKind`、`TaskState` 定义在 `src/main.cpp`：

- 批量复制 / 剪切 / 粘贴、移入回收站、永久删除、还原和清空回收站在工作线程执行；
  新建文件夹、重命名和属性查看保持同步。
- 工作线程只捕获路径、标题和计数，通过 `TaskManager::setTotal()` / `update()` 回报进度；
  不要在工作线程调用 `i18n` 或访问 `App` / curses 状态。
- 粘贴冲突在 UI 线程预先确认，工作线程只执行已计算的计划。
- `pollTasks()` 在 100ms 输入超时和每次输入后调用，推进旋转帧、刷新完成状态并在任务完成时刷新目录；
  `pollDirectory()` 同时轮询目录读取结果。
- 主循环使用 `timeout(100)`，保证任务和目录读取运行期间仍能响应输入和动画。
- `showTaskCenter()` 是独立窗口事件循环，使用 `wtimeout(win, 100)` 实时刷新任务快照；
  支持滚动、鼠标滚轮、关闭按钮和键盘导航。
- `taskButtonRect` 由 `computeLayout()` 计算，`drawStatus()` 绘制；悬停签名使用 `90000`。
- `TaskManager` 析构时会 join 所有工作线程，因此退出程序会等待后台任务结束。

### 目录读取

`Entry`、`DirLoadResult`、`DirectoryLoader` 和 `loadDirectory()` 定义在 `src/main.cpp`：

- `DirectoryLoader` 为每次请求启动 `std::async(std::launch::async)`，通过
  `dirGeneration` 丢弃过期结果；不要复用 `TaskManager` 执行目录读取。
  活动面板使用 `dirLoader`；切换标签页或焦点时已加载的 `panes[id]` 缓存保留，
  切回时先显示缓存再 `refresh()` 刷新。
- 工作线程只捕获路径、`showHidden` 和 fallback 标志，返回 `DirLoadResult`；
  不要在工作线程调用 `i18n`、`typeFor()` 或访问 `App` / curses 状态。
- `typeFor()` 和 `sortEntries()` 在 UI 线程应用结果时执行；`pollDirectory()`
  负责保留光标 / 选择、处理导航失败回退和启动路径 fallback。
- `entries` 是活动面板经过搜索过滤后的可见列表，原始目录项保存在 `allEntries`；
  `applySearchFilter()` 负责由 `allEntries` 生成 `entries` 并保持光标 / 选择有效。
  `refresh()` 只发起请求；主循环在 100ms 超时和每次输入后同时调用
  `pollTasks()` 与 `pollDirectory()`。`dirLoading` 为真时列表显示
  `LoadingDirectory`。分屏时非活动面板的最终结果保存在各自的 `panes[id]` 缓存中，
  活动目录读取只更新当前活动面板；`pollDirectory()` 的失败回退写回标签页前必须检查
  `activePane == 0`。
- 快速连续切换目录时，旧代次结果会被忽略；导航失败时恢复到上一个有效目录。
- 权限错误通过 `DirLoadResult::permissionDenied` / `deniedPath` 传回 UI；
  `permissionDeniedDialog()` 弹出提示并建议以 sudo 重新启动 TExplorer。
- 不要在 UI 线程对网络路径执行 `fs::is_directory()` / `fs::weakly_canonical()`
  等可能阻塞的操作；绘制期的路径比较使用 `samePathFast()`。
- `DirectoryLoader` 析构时会 join 所有读取线程，因此退出程序会等待目录读取结束。
- 路径补全使用 `PathCompleter` 异步读取父目录，工作线程只捕获路径 / 前缀并在 UI 线程应用结果；
  `pollPathCompletion()` 在 100ms 超时和每次输入后调用，`pathCompletionGeneration` 丢弃过期结果。

### 平台抽象

文件系统、路径、时间、可执行权限、隐藏文件、主目录、回收站、外部打开等
平台相关逻辑应通过 `plat::` 接口实现，不要在主 UI 代码中直接写 `#ifdef _WIN32`。

常用接口：

- `plat::pathToUtf8()` / `plat::pathFromUtf8()` / `plat::joinPath()`
- `plat::statFile()` / `plat::isExecutable()` / `plat::isHidden()`
- `plat::homeDir()` / `plat::trashBaseDir()`
- `plat::executableDir()`
- `plat::openExternal()`
- `plat::charWidth()`、`plat::enableMouseMotion()` / `disableMouseMotion()`

### UTF-8 与终端宽度

项目大量使用中文、emoji 和宽字符。不要用 `std::string::size()` 计算显示宽度。

- 使用 `utf8Cols()` 计算列宽。
- 使用 `utf8Clip()` / `fitCols()` / `fitRight()` / `centerCols()` 截断或填充。
- 使用 `wput()` 写入固定宽度的文本，它会自动填充空格并应用属性。
- 内部路径使用 `fs::path`；与 UI/字符串交互时再转换为 UTF-8。
- 避免在源码中直接拼接设备相关的绝对路径。

### 多语言文本

- 所有用户可见文本都应通过 `i18n::tr(Key)` 或 `i18n::tf(Key, ...)` 获取，
  不要在 `main.cpp` / `platform.cpp` 中新增硬编码界面文字。
- `src/i18n.h` 定义 `Lang` 和 `Key`；`src/i18n.cpp` 的文本表按
  English / 简体中文 / 繁體中文 / 梗体中文四列维护。
- 新增文本时同时补齐四个语言；格式串使用 `%s`、`%zu`、`%%`，并保持参数顺序一致。
- 英文单复数使用 `i18n::itemWord(n)`；中文可复用同一词。
- 语言优先级：`--lang` > `TEXPLORER_LANG` > 可执行文件同目录的 `config.json` >
  `LC_ALL` / `LC_MESSAGES` / `LANG` > 简体中文。
- `config.json` 保存 `language`、`theme`（`dark|light|classic`）和
  `highContrast`；首次运行自动创建，设置面板修改后写回。
  读写失败不应阻止启动，保存失败时给用户提示。
- `plat::executableDir()` 用于定位可执行文件目录，不要把配置路径硬编码到源码。
- 启动参数 `--lang en|zh|zh_TW|meme`；运行中通过动作菜单的“设置”面板切换语言。
- 切换语言后调用 `rebuildQuickItems()` 和 `refresh()`，使侧边栏、表头、状态栏等立即更新。
- 主题由 `Theme` 枚举和 `applyTheme()` 统一应用；不要在绘制代码里散落颜色值。
- 设置面板的下拉框使用 `popupChoice()`，保持键盘、鼠标和悬停行为与动作菜单一致。
- `plat::userLocations()` / `rootLocations()` 的标签也使用 `i18n`，不要在平台层硬编码。
- 不要用 `OK` 作为 `Key` 名称：curses 会定义同名宏，使用 `Key::Ok`。
- 梗体中文包含刻意加入的 Linux 梗；调整文案时保留这种风格，不要改成正式翻译。

### 布局与命中测试

- 所有布局矩形由 `computeLayout()` 统一计算。
- 绘制函数会填充用于点击/悬停的矩形列表，例如 `toolbarButtons`、`tabButtons`、
  `tabCloseButtons`、`crumbRects`、`sidebarRects`。
- 主界面的悬停高亮依赖 `hoverSignature()` 和 `mouseHover()`。
  新增或移动可交互控件时，必须同时更新绘制逻辑和 `hoverSignature()`，
  否则鼠标移动时可能不会重绘，或悬停状态残留。搜索框使用 `searchBoxRect`，
  由 `computeLayout()` 计算，`hoverSignature()` 返回 `45000`。
- 点击地址栏面包屑后的空白区域（`crumbAreaX` 到搜索框之间，且未命中 `crumbRects`）进入
  `pathEditing`，保留当前路径且光标停在末尾（不全选）；`startPathEdit()` /
  `commitPathInput()` 处理输入，`Enter` 解析相对路径和 `~` 后调用 `navigate()`，`Esc` 取消；
  `←` / `→` / `Home` / `End` 移动 `pathCursor`，`Backspace` / `Delete` 删除光标前 / 后字符；
  `Tab` 由 `requestPathCompletion()` 异步补全，单一匹配补全完整路径，多匹配补全公共前缀并显示候选。
- 搜索框和路径编辑框通过 `drawInput()` 绘制反显方块光标（`attr ^ A_REVERSE`），内容超宽时水平裁剪并保证光标可见。
- 滚动条是单列滑块：非活动 `⏐`，悬停/拖动 `┃`；拖动区域为最后两列（`activeScrollbarX()`）。
  分屏时滚轮只滚动活动面板。
- 对话框和右键菜单是独立窗口，通过 `REPORT_MOUSE_POSITION` 处理悬停；
  修改它们的按钮/菜单项布局时，同步更新悬停命中逻辑。
- 每个非根面板的 `closeRect` 由 `computeLayout()` 计算，仅在 `splitShown` 时有效；
  点击非活动面板时首次点击只切换焦点，不选择项目；右键非活动面板同样只切换焦点。

### 颜色与主题

- 主题通过 `Theme` 枚举选择：深色、浅色、经典，均通过 `assume_default_colors()`
  设置自己的默认背景。
- 深色沿用深灰 256 色配色，默认背景为深灰。
- 浅色使用黑字白底，自定义色对背景使用 256 色白（231）。
- 经典主题复刻初代配色：黑底白字，选中项黑底青色，框架使用 `A_REVERSE`。
- 高对比度开启时加粗控件，并改用纯黑/纯白配黄、青、蓝强调色，增强选中和悬停对比。
- 256 色终端使用主题对应的 6 组颜色（其中第 6 组用于拖拽分屏的目标区域遮罩）；非 256 色终端回退到基础 ANSI 色 /
  `A_REVERSE` / `A_BOLD`。
- 禁用控件不应显示悬停高亮。

### 标签页、分屏与全局设置

- 每个标签页独立保存路径、历史、选择、光标、滚动、排序以及整套分屏布局；切换标签页会切换
  整套布局，非活动标签页的分屏状态保留在 `tabs[i].saved` 中。
- `showHidden`、`showSidebar` 等视图设置是全局的，所有标签共享。
- 新增面板视图字段时，检查 `ViewState`、`PaneState`、`Workspace`、`TabState::saved`、
  `snapshotView()` / `loadViewState()`、`saveActiveTabWorkspace()` / `loadTabWorkspace()`、
  `saveActivePane()`、`activatePane()`、`openSplitFromTab()`、`closePane()` 和绘制缓存。
- 拖标签到其他标签页的面板会把来源标签页的整套 workspace（重映射 id 后）并入目标标签页，
  同时从标签栏移除来源标签页；拖到自身标签页的面板会复制当前活动面板到新分屏并保留标签页。
- 非根面板关闭按钮和活动非根面板的 `Ctrl+W` 调用 `closePane()`：把该面板移出分屏、插入为
  紧跟源标签页的新标签页，并保留其缓存/视图；若关闭的是活动面板则聚焦相邻面板。根面板聚焦时
  `Ctrl+W` 或点击标签页关闭按钮会关闭整个标签页及其全部分屏。

### 回收站

- Linux：遵循 freedesktop.org Trash 规范，位于 `~/.local/share/Trash`
  （可通过 `XDG_DATA_HOME` 修改）。
- Windows：位于 `%LOCALAPPDATA%\TExplorer\Trash`，由程序自行管理，不是系统回收站。
- 回收站中不支持复制、剪切、粘贴、重命名和新建文件夹。
- Linux 的 `uninstall.sh --purge` 只删除 `~/.texplorer/`，不会删除
  `~/.local/share/Trash` 中的回收站数据。

### 打开外部程序

- Linux：普通文件使用 `nano` 编辑，打开前暂停 TUI，退出后恢复；可执行文件直接运行。
- Windows：使用系统默认程序打开，不暂停 TUI。
- 打开外部程序前后要正确处理鼠标模式、终端状态和 `endwin()` / 恢复逻辑。

## 构建与运行

Linux / macOS：

```bash
cmake -S . -B build
cmake --build build -j
./build/TExplorer [目录]
./build/TExplorer --lang en [目录]
./build/TExplorer --lang zh_TW [目录]
./build/TExplorer --lang meme [目录]
```

Windows（MinGW-w64 + Ninja）：

```powershell
cmake -S . -B build -G Ninja
cmake --build build
.\build\TExplorer.exe [目录]
```

Windows（MSVC）：

```powershell
cmake -S . -B build
cmake --build build --config Release
```

无网络时可指定本地 PDCursesMod 源码：

```powershell
cmake -S . -B build -G Ninja -DTEXPLORER_PDCURSES_SOURCE=<相对或本地路径>
cmake --build build
```

注意：PDCursesMod 固定使用一个晚于 v4.5.4 的提交，因为 v4.5.4 的 CMake 文件
依赖 `CMAKE_SOURCE_DIR`，不适合作为子目录/FetchContent 使用。

## 验证

本项目目前没有自动化测试。修改后至少执行：

1. 全量构建，确认无警告：

   ```bash
   cmake --build build --clean-first -j
   ```

2. 基本启动：

   ```bash
   ./build/TExplorer --help
   ```

3. 手动检查受影响功能：
   - 键盘导航、标签页切换/关闭、地址栏和面包屑
   - 分屏：拖标签到面板上 / 下 / 左 / 右边缘分别创建对应方向分屏、拖到中心默认向下；
     拖其他标签页入分屏会把来源标签页整套布局并入并关闭来源标签页，拖自身标签页会复制当前
     面板并保留标签页；切换标签页后各自分屏布局保留；连续分屏得到 3 个及以上面板；
     各面板独立导航和搜索、点击面板切换焦点；点击非根面板 `×` 或聚焦时 `Ctrl+W` 将面板
     恢复为紧邻源标签页的新标签页，关闭活动面板后聚焦相邻面板；主面板聚焦时 `Ctrl+W` 关闭
     整个标签页及其分屏；最后一个分屏关闭后恢复单面板和导航窗格
   - 文件选择、多选、排序、隐藏文件、侧边栏
   - 搜索框：`/` / `Ctrl+F` / 鼠标点击聚焦、实时过滤、无结果提示、`←` / `→` 光标移动与
     按光标插入 / 删除、`Esc` 清除、刷新保留筛选、切换目录清除搜索
   - 地址栏空白处点击输入路径：不清空且不全选当前路径、相对路径 / `~`、`Enter` 跳转、`Esc` 取消、
     切换搜索框焦点、`←` / `→` / `Home` / `End` 移动光标、`Tab` 路径补全（单一匹配 / 公共前缀 / 无匹配）
   - 右键菜单、对话框、输入框
   - 鼠标点击、双击、滚轮、悬停、滚动条拖动
   - 窄终端和窗口 resize
   - 中文、emoji、宽字符截断
   - 四种界面语言、`--lang`、`TEXPLORER_LANG` 和设置面板语言切换
   - 设置面板的语言 / 主题下拉框、高对比度开关、帮助 / 关于和悬停 / 鼠标操作
   - 深色、浅色白底、经典初代配色和高对比度配色
   - `config.json` 的读取、首次创建、语言 / 主题 / 高对比度写回和不可写时的失败提示
   - 窄终端下的设置面板
   - 回收站操作
   - 后台粘贴、移入回收站、永久删除、还原和清空回收站
   - 任务中心按钮的旋转指示、悬停、点击、实时进度和结果状态
   - 后台任务运行期间键盘 / 鼠标仍可响应，任务完成后列表自动刷新
   - 慢速目录读取期间界面仍可操作，列表显示加载提示，完成后显示最新结果
   - 快速连续切换目录时只应用最新结果，旧结果不会覆盖当前目录
   - Linux 下 `nano` 打开/退出后的 TUI 恢复
   - Windows 下的路径、磁盘列表、默认程序打开（如环境可用）

无头环境下可使用 tmux 做 TUI 验证；tmux 中需要开启鼠标：

```tmux
set -g mouse on
```

测试鼠标时注意：ncurses 的 `MEVENT` 坐标是 0 基，而 X10 协议输入是 1 基。
合成点击 / 拖拽时建议在 press、release（以及拖拽 motion）之间留短暂间隔，避免多个事件被合并；
不要依赖真实鼠标；必要时可用合成事件，但最终应尽量在真实终端中复核。

## 安装与卸载脚本

### Linux

`install.sh`：

- 从 GitHub Release 获取最新版本，或通过 `--version` 指定标签。
- 按 Linux / 架构自动选择资源，也支持 `--asset` 手动指定。
- 下载到 `~/.texplorer/TExplorer`。
- 创建 `/bin/TExplorer` 符号链接；无权限时使用 `sudo`。
- 支持 `GITHUB_TOKEN` / `GH_TOKEN` 避免 API 限流。
- 目前要求 Release 资源是裸可执行文件（ELF 或 shebang 脚本），不支持压缩包。

`uninstall.sh`：

- 删除 `/bin/TExplorer` 和 `~/.texplorer/TExplorer`。
- 仅当符号链接指向本程序时删除；`--force` 可强制删除。
- 目录为空时自动删除；`--purge` 递归删除整个 `~/.texplorer/`。
- `--name` 可匹配自定义链接名。

### Windows

`install.ps1`：

- 从 GitHub Release 下载 `.exe`。
- 安装到 `%LOCALAPPDATA%\Programs\TExplorer`。
- 将安装目录加入当前用户 `PATH`；`-NoPath` 可跳过。
- 支持 `-Version`、`-Asset`、`-Repo`、`-InstallDir`。
- 会检查下载文件是否为 Windows 可执行文件。

`uninstall.ps1`：

- 删除程序和用户 `PATH` 中的安装目录。
- 默认保留回收站数据和 `config.json`；`-PurgeData` 删除两者。
- 支持 `-InstallDir`。

修改安装目录、链接名、Release 资源命名或卸载行为时，必须同时更新对应平台的
安装/卸载脚本和 `README.md`。

## 修改约定

- 使用 C++17，保持现有代码风格。
- 不引入新依赖，除非确有必要并说明原因。
- 优先使用 `plat::` 抽象，不要把平台逻辑散落在 `main.cpp`。
- 新增耗时文件操作时使用 `TaskManager` 后台执行，不要把批量操作放回 UI 线程。
- 所有显示文本按 UTF-8 处理，使用已有的宽度计算工具。
- 新增或修改用户可见文本时，必须同步更新 `src/i18n.cpp` 的四种语言。
- 不要用设备相关的绝对路径写文档或示例；使用 `./build`、`~/.texplorer`、
  `%LOCALAPPDATA%` 等相对/平台路径。
- 注释保持克制，只在逻辑不直观时添加。
- 不要主动提交、amend、push 或创建 PR；只有用户明确要求时才执行。
- 修改用户可见行为后，同步更新 `README.md`；修改 Agent 工作方式后，更新本文件。

## 提交前检查

- `git status` 和 `git diff` 确认只包含预期修改。
- 完整构建通过且无警告。
- 至少做一次相关功能的手动验证。
- 确认没有写入设备相关的绝对路径或临时文件。
- 除非用户明确要求，否则不要提交。
