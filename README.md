# EndfieldIME · 终末地输入法

基于 [小狼毫 Weasel](https://github.com/rime/weasel) 与 [Rime](https://rime.im/) 修改的 Windows 开源输入法。保留 RIME 的输入方案体系，并按 endfield-ui 规范重做了候选窗、安装流程、输入统计与设置中心。项目沿用 GPLv3，原项目致谢见文末。

[下载 EndfieldIME](https://github.com/Murchey/EndfieldIME/releases) · [Windows CI](https://github.com/Murchey/EndfieldIME/actions/workflows/ci.yml) · [Star 趋势](#star-趋势) · [用户指南](#用户指南) · [开发者文档](#开发者文档)

![EndfieldIME 终末地风格横向深色候选窗：终末地、终末、终端、终结](docs/images/candidate-demo.png)

*终末地风格横向深色候选窗：信号黄纯文字高亮，候选窗由产品 Direct2D 渲染代码输出（隔离预览）。*

## Star 趋势

<a href="https://www.star-history.com/?repos=Murchey%2FEndfieldIME&amp;type=date&amp;legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=Murchey/EndfieldIME&amp;type=date&amp;legend=top-left&amp;theme=dark" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=Murchey/EndfieldIME&amp;type=date&amp;legend=top-left" />
    <img src="https://api.star-history.com/chart?repos=Murchey/EndfieldIME&amp;type=date&amp;legend=top-left" alt="EndfieldIME GitHub Star 趋势图" width="760" />
  </picture>
</a>

*图表由 [Star History](https://www.star-history.com/?repos=Murchey%2FEndfieldIME&type=date&legend=top-left) 依据 GitHub Stargazers 数据自动生成，随 Star 数更新；点击可查看交互版本。*

## 用户指南

### 功能亮点

- **兼容 RIME 方案**：继承 RIME 的输入方案体系，内置 9 套常用桌面方案，也支持导入方案文件夹或单个 YAML；在文本框中按 `F4` 呼出方案选单。
- **重新设计的候选窗**：深色、浅色、跟随系统与经典外观；横向、纵向、竖排、全屏排布；纯文字高亮、三档候选入场动效与可选角落等高线。
- **输入速度统计**：累计字数、候选确认占比、每字按键数、峰值与平均速度、删除占比，支持累计和按日查看，仅在本机记录聚合数据。
- **更易用的安装与设置**：安装时直接勾选输入方案，部署阶段与已用时间实时可见；六个设置分区统一管理外观、输入、方案、词典、备份与兼容选项。
- **开源、可并存**：GPLv3 许可，使用独立的注册表键和用户数据目录，可与原版小狼毫并存。

### 安装与首次使用

#### Windows 安装

- **系统与安装包**：安装程序最低要求 Windows 8.1，会请求管理员权限；发行包为 `EndfieldIME-<version>-windows-installer.exe`，内含 x86/x64 输入法模块。
- **首次安装的数据目录**：优先使用当前用户“文档”已知文件夹下的 `EndfieldIME`（通常显示为 `文档\EndfieldIME`）。如果该位置不可用，安装器会提示改用 `%APPDATA%\EndfieldIME`，或让用户另选本地文件夹；取消则停止安装。
- **安装方案选择**：安装器会打开“选择输入方案”窗口，列出当前可用的输入方案。勾选一个或多个方案后点“安装所选方案”，部署进度窗口会显示当前阶段和已用时间；点“跳过方案选择”会沿用现有方案并继续完成安装，不会清空已有配置。
- **程序与用户数据分开**：程序文件默认安装到 `%ProgramFiles%\EndfieldIME\endfieldime-<version>`（目录名随版本号变化）；用户数据默认在文档目录，可在设置中更换。
- **命令行安装（可选）**：`WeaselSetup.exe /si` 为静默安装；`/si-ui` 为静默安装但允许在文档目录不可用时弹出目录回退提示；`/userdir:<dir>` 直接指定用户数据目录。

![安装器：安装 EndfieldIME，选择输入方案](docs/images/install-picker.png)

*安装器“选择输入方案”界面：可勾选多套方案，也可跳过并沿用现有配置（隔离测试配置）。*

![部署阶段：正在恢复输入服务，第 4 / 4 阶段，已用 1 秒](docs/images/install-progress.png)

*部署进度窗口：显示当前阶段、进度条与已用时间（隔离测试配置）。*

安装完成后，用 `Win+Space` 或语言栏启用 EndfieldIME，即可在文本框中输入。

#### 打开设置与重新部署

- 右键任务栏的中／英状态图标，选择“输入法设定”打开设置中心，选择“输入统计”查看统计。中英文切换时，该状态图标会同步变化。
- 在“高级与兼容”中可打开用户数据目录，或更换方案数据目录。
- 手动修改配置文件后，从任务栏图标选择“重新部署”，让 Rime 载入更改。

更多输入方案与配置说明见 [Rime 定制指南](https://github.com/rime/home/wiki/CustomizationGuide) 和 [Weasel Wiki](https://github.com/rime/weasel/wiki)。

### 输入方案与切换

在任意文本框中切换到 EndfieldIME 后，按 **F4** 打开 Rime 的“方案选单”，切换当前输入方案与方案选项。方案选单的改动会写入用户配置；完整的外观与数据设置请从任务栏图标的“输入法设定”进入。

安装包内置以下桌面方案：

| 类型 | 内置方案 |
| --- | --- |
| 全拼（默认） | 雾凇拼音（`rime_ice`） |
| 双拼 | 小鹤双拼、自然码双拼、微软双拼、搜狗双拼、紫光双拼、智能ABC双拼、拼音加加双拼（共 7 套） |
| 五笔 | 极点五笔 86 |

安装时选中的方案会写入用户配置（`default.custom.yaml`），之后 F4 只在这些可用方案之间切换。方案列表与默认方案定义在 [`schemas/data/default.yaml`](schemas/data/default.yaml) 的 `schema_list` 中，发行清单见 [`schemas/bundle.json`](schemas/bundle.json)，默认方案为 `rime_ice`。

“方案与导入”页还支持启用/停用方案、导入方案文件夹或单个 YAML、应用方案并部署；导入保持方案的目录结构，不会覆盖你已有的用户文件。

下载到的方案包通常是 `.zip` 压缩包，可以直接点“导入压缩包”选择，不需要先手动解压：程序会在临时目录里解包、按同样的规则筛选文件，然后走和文件夹导入完全相同的检查与部署流程。压缩包里如果只包了一层目录，会自动展开到用户目录，方案依旧能被 Rime 找到。

支持存储与 Deflate 压缩（绝大多数下载包用的是这两种），不支持加密包和分卷包。读取时只接受方案需要的文件类型——`.schema.yaml`、`.dict.yaml`、其它 YAML、`.txt`、`.lua`、`.json`、`.gram`、`.ocd2`、`.db`；README、图片和可执行文件会被跳过，`build`、`logs`、`sync` 等运行目录也不会导入。

压缩包内的中文文件名会按 UTF-8、GB18030 依次尝试解码，因此国内打包工具生成的旧式压缩包也能正确还原目录名。

### 候选窗：外观、布局与动效

默认外观为“终末地、深色、横向”；可在设置中切换深色、浅色、跟随系统，以及横向、纵向、竖排、全屏四种排布。

![浅色主题横向候选窗：终末地、终末、终端、终结](docs/images/candidate-light.png)

*浅色主题横向候选窗（隔离预览）。*

![纵向深色候选窗：终末地、终末、终端、终结](docs/images/candidate-vertical.png)

*纵向深色候选窗（隔离预览）。*

#### 默认设置与候选间距

下表是新建配置时的默认值；大部分选项可在“输入法设定”的“输入与候选”或“外观与动效”中修改。

| 设置 | 默认值 | 可选范围 / 说明 |
| --- | --- | --- |
| 每页候选数 | 7 | 1–9；填 0 表示跟随当前方案的 `menu/page_size` |
| 候选词间距 | 10 个逻辑像素 | 0–40；随候选窗 DPI 缩放 |
| 候选字号 | 继承方案 | 8–72 pt；填 0 表示继承方案字号 |
| 行内预编辑 | 开启 | 在光标处显示正在输入的编码；可关闭 |
| 候选纯文字高亮 | 开启 | 仅用文字颜色标记当前候选；可关闭或自选颜色 |
| 候选入场动效 | 完整 | 关闭 / 轻量 / 完整；系统关闭动画时自动不播放 |
| 外观 | 终末地、深色、横向 | 终末地 / 经典；浅色 / 深色 / 跟随系统；横向 / 纵向 / 竖排 / 全屏 |

候选数填 0 和字号填 0 都表示“跟随方案”，不是关闭候选或隐藏文字。候选间距按逻辑像素保存，在屏幕上按候选窗 DPI 缩放；修改后需要让输入服务重新载入设置。

行内预编辑在密码框中不会显示输入编码：输入法会检测密码输入场景并关闭行内预编辑。

### 设置中心

右键任务栏图标并选择“输入法设定”即可打开设置中心，共六个分区：

| 分区 | 可调整的内容 |
| --- | --- |
| 外观与动效 | 主题、深浅模式、候选排布、字号、角落等高线、候选入场动效 |
 | 方案与导入 | 启用或停用方案、导入压缩包、导入方案文件夹或单个 YAML、应用方案并部署 |
| 用户词典 | 备份快照、恢复快照、导出词条、导入词条 |
| 备份与恢复 | 选择性备份、导出和恢复配置；恢复时只写入所选配置并重新部署 |
| 高级与兼容 | 打开经典设置、打开用户数据目录、查看 Saira 字体许可、更改方案数据目录 |
| 输入与候选 | 行内预编辑、候选数、间距、纯文字高亮、候选字体与字号、记录输入统计 |

![设置中心：外观与动效，浅色主题，含候选预览与配色方案](docs/images/settings-appearance.png)

*外观与动效（浅色主题，隔离测试配置）：主题、排布、字号、等高线、动效与实时候选预览。*

![设置中心：输入与候选，含每页候选数、间距、预览与候选字体导入](docs/images/settings-input.png)

*输入与候选（隔离测试配置）：候选数、间距、行内预编辑、纯文字高亮、候选字体与统计开关。*

![设置中心：方案与导入，左侧列出 9 套内置方案](docs/images/settings-schemes.png)

*方案与导入（隔离测试配置）：9 套内置方案、启用/停用、导入与应用部署。*

![设置中心：用户词典，提供备份快照、恢复、导出与导入](docs/images/settings-dictionary.png)

*用户词典（隔离测试配置）：用户词库不包含在配置备份中，词条交换与恢复请使用本页。*

![设置中心：备份与恢复，可选择性备份和恢复配置](docs/images/settings-backup.png)

*备份与恢复（隔离测试配置）：按需选择配置并创建或恢复备份。*

原有 Rime 同步、重新部署和经典设置入口保留在设置中心中。

### 字体

- **界面字体**：Saira（SIL Open Font License 1.1）随程序以资源嵌入，不安装到系统字体目录；中文使用 Microsoft YaHei，高对比度模式回退到系统字体。可在“高级与兼容”中查看 Saira 字体许可。
- **候选字体**：支持导入 TTF/OTF 单字体面文件，单个文件最大 64 MiB；导入时会校验字体是否可读，校验失败会提示错误。
- **存放位置**：导入的字体复制到用户数据目录下的 `endfield-fonts`，选择记录在 `endfield.font.yaml`；不会注册为系统字体，也不会安装到系统。
- **应用与恢复**：导入后立即用作候选字体；点“恢复方案字体”可移除当前选择，回到方案自带字体。导入字体未覆盖的字形会回退到系统字体。
- **候选字号**：默认继承方案；可在“外观与动效”中设为 8–72 pt，或直接使用“大字 24 pt”。

### 数据位置与迁移

- **用户数据目录**：首次安装默认是 `文档\EndfieldIME`。如果文档目录不可用，安装器会提示改用 `%APPDATA%\EndfieldIME`，也可自选本地文件夹。安装器会复用已有的用户目录。
- **记录位置**：当前用户数据目录记录在 `HKCU\Software\Murchey\EndfieldIME` 的 `RimeUserDir` 值中。
- **目录内容**：用户配置（如 `default.custom.yaml`）、外观设置（`endfield.appearance.yaml`）、候选字体选择（`endfield.font.yaml`）、输入统计（`endfield.input-stats.tsv`）和用户词库等都位于该目录。
- **更换目录**：打开“输入法设定 → 高级与兼容 → 更改方案数据目录…”，选择一个空文件夹。程序会把方案、设置、词库、字体和统计复制到新目录，校验后切换；原目录不会删除。未保存的设置不会带到新目录，操作完成后设置窗口会关闭。
- **不迁移的内容**：`build`、`logs`、`sync` 等可重建缓存，以及 `.log`、`.tmp`、`.lock`、`.swp` 文件不会被复制。
- **与小狼毫并存**：EndfieldIME 使用独立的注册表键和独立的用户数据目录，不会自动读取或迁移原版小狼毫的配置、词库；两套输入法可以并存。

### 输入统计与隐私

右键任务栏的中／英状态图标，选择“输入统计”，可查看累计和按日统计。统计文件位于当前用户数据目录，并随“更改方案数据目录”一起复制。

> **演示数据说明**：下方截图取自隔离测试配置，仅用于展示界面；其中的数字不是任何真实用户的输入数据。

![输入统计界面：累计输入字数、峰值速度、平均速度、删除占比与每日统计](docs/images/input-stats.png)

*输入统计（隔离测试配置，图中数字仅作界面演示）。*

统计页面显示以下指标：

| 指标 | 口径 |
| --- | --- |
| 累计输入字数 | 候选确认字数 + 直接上屏字数（标点、英文、数字、回车原文） |
| 候选确认占比 | 候选确认字数 ÷ 累计输入字数 |
| 每字按键数 | 已处理按键 ÷ 累计输入字数；越低说明方案越省键 |
| 峰值速度 | 任意固定 60 秒窗口内输入字数的最大值，单位“字/分” |
| 平均速度 | 累计输入字数 ÷ 活跃输入毫秒数，折算为“字/分”；不含空闲停顿 |
| 删除占比 | 退格/删除键次数 ÷ 输入法处理的按键和透传删除键次数 |

直接上屏的标点、英文、数字和回车原文计入“直接上屏”，与候选确认分开累计，两者相加就是输入字数；速度与每字按键数都按输入字数计算。组合字符按显示的字数计。旧版统计文件按候选确认读取，直接上屏从 0 开始。

可以在“输入法设定 → 输入与候选 → 记录输入统计”关闭统计。关闭后不再累计新数据，已有记录保留，重新开启后继续累计。

隐私边界：统计只保存聚合计数和时长，不保存按键序列、上屏文本、预编辑内容、剪贴板内容、应用名或窗口标题，也不保存每次按键的时间戳。统计文件是纯文本 TSV，只包含版本、累计行、按日的数值行和 `YYYY-MM-DD` 本地日期。

活跃时长的口径是：相邻两个已记录事件的时间间隔大于 0 且不超过 5000 毫秒时，才计入活跃毫秒；更长的间隔视为空闲，不计入。首次事件不产生间隔；跨午夜的短间隔归入后一个事件所在的本地日期。峰值速度使用固定 60 秒滚动窗口统计输入字数，而不是瞬时值。

统计文件最多保留 4096 个日行，文件上限为 4 MiB；超出后丢弃最旧的日行，但累计行继续保留完整总数。如果统计文件损坏或由更新版本写入，程序不会覆盖它，提示读取错误并保留原文件。

### 检查更新

“检查更新”只打开本项目的 [Releases](https://github.com/Murchey/EndfieldIME/releases) 页面，不会自动下载或自动安装。当前没有 EndfieldIME 的签名更新源，因此不使用小狼毫的自动更新源。

### 兼容性与范围

- **与小狼毫共存**：使用独立的输入法注册和独立的用户数据目录；不会自动读取或迁移原版小狼毫的配置或词库。
- **更新方式**：当前通过 Releases 页面手动检查更新；没有签名更新源，也不会自动下载安装。
- **候选窗**：按 endfield-ui 规范绘制，不使用游戏素材；支持暗色、浅色与经典外观，默认使用暗色横排。
- **范围**：继承 RIME 的输入方案体系，内置 9 套桌面方案并支持继续导入；不承诺安装包预装 Rime 社区的全部方案。

## 下游分支列表

以下项目由不同开发者独立开发与维护，相关问题请前往对应仓库反馈。

| 平台 | 项目 | 简介 |
|---|---|---|
| macOS | [EndfieldIME-MacOS](https://github.com/triplepiers/EndfieldIME-MacOS) | 基于鼠须管（Squirrel）的终末地风格主题，提供交互式安装、配置与卸载工具。由 [@triplepiers](https://github.com/triplepiers) 独立维护。 |

## 开发者文档

### 仓库结构

| 目录 | 内容 |
| --- | --- |
| `WeaselTSF/` | TSF 文本服务、语言栏与输入状态 |
| `WeaselServer/` | 输入服务进程与托盘图标菜单 |
| `WeaselUI/` | 候选窗 Direct2D 渲染、外观、主题与动效 |
| `WeaselDeployer/` | 设置中心、安装方案选择、部署进度、输入统计与维护操作 |
| `WeaselSetup/` | 安装程序 |
| `RimeWithWeasel/` | Rime 集成 |
| `WeaselIPC/`、`WeaselIPCServer/` | 输入法进程间通信的客户端与服务端 |
| `schemas/` | 内置方案数据、默认方案列表与发行清单 |
| `scripts/release/`、`.github/workflows/` | 发布脚本、CI 与 Release 工作流 |
| `test/UI-verification/` | 候选窗、设置、统计与安装流程的原生界面验证宿主 |
| `resource/` | 品牌图标、输入状态图标等资源 |

### 构建

手动改版本号时，编辑仓库根目录的 [VERSION](VERSION)，只写一行数字版本，例如 `1.0.0`；显式指定的 `-Tag` 优先于该文件。

安装以下工具后，在普通命令提示符中执行构建脚本。脚本会自动加载 Visual Studio 开发环境。

- Visual Studio 2022 C++ Build Tools，包含 x86/x64、ARM、ARM64、ARM64EC 编译工具及 ATL
- Windows SDK（CI 使用 10.0.19041.0）
- Git for Windows、NuGet CLI
- NSIS（默认查找 `%ProgramFiles(x86)%\NSIS\Bin\makensis.exe`）

```bat
build_release.bat
build_release.bat -Tag v1.0.0
build_release.bat -Builder xmake -Tag v1.0.0
```

默认使用 MSBuild；安装 xmake 后可加 `-Builder xmake`。产物位于 `dist/<version>/`，包含安装包、调试符号压缩包和 SHA-256 校验清单。未指定标签时，目录名附带当前 Git 提交短哈希；xmake 构建的文件名和校验清单使用 `-xmake` 后缀。

#### 依赖与构建参数

- 本地默认优先复用完整的 Boost、Rime、WinSparkle 和方案数据，读取本机 `env.bat` 中的路径与 SDK 设置；首次依赖不全时才进入准备流程。
- `-RimeTag <tag>` 可指定 Rime 版本（默认 `1.18.0`）。
- `-BoostUrl <url>` 可指定 Boost 1.84 的 `.7z` 下载地址。
- `-GitHubProxy https://v6.gh-proxy.org` 可让 Git 子模块与 Rime 下载走代理；脚本对低速网络设置了宽容的 `http.lowSpeedLimit` / `http.lowSpeedTime`，网络中断时会有限重试，仍失败可在修复网络后重跑并从缓存续传。
- `-Source` 可显式重建固定版本的 WinSparkle；源码、已完成的递归子模块和 NuGet 缓存在 `deps/winsparkle-*`。
- `-PrebuiltWinSparkle` 可跳过 WinSparkle 的联网构建，但会使用仓库内较旧的 WinSparkle 二进制并显示警告；CI 始终从固定源码构建。

#### 环境注意

- 如果默认 Windows SDK 为 10.0.26100，32 位 ARM 编译会失败；请设置 `set SDKVER=10.0.19041.0`（或 `10.0.22621.0`）后重试。
- Boost 源码建议放在短路径（如 `C:\b`）并通过 `BOOST_ROOT` 指向它，以避开 b2 的长路径限制。

CI 工作流在 Windows Server 2022 上分别构建 MSBuild 与 xmake 变体，并运行发布脚本、语言配置和升级相关测试；发布流程使用 MSBuild 产物。

### 原生界面验证工具

`test/UI-verification/` 提供使用产品渲染代码的原生验证宿主，适用于候选窗、设置、统计、方案选择与部署进度的界面回归和截图采集。

- `candidate_preview.cpp` 链接产品 `WeaselUI.lib`，使用 Direct2D 路径渲染候选窗；支持 `--dark`、`--horizontal`、`--font=14`、`--motion=0|1|2`、`--capture=<dir>`、`--cancel-at=60` 等参数。
- `settings_preview.cpp` 与 `stats_preview.cpp` 分别用于设置中心和输入统计界面；统计夹具明确只作演示。
- `test-settings-interactions.ps1`、`test-install-progress.ps1`、`test-install-picker.ps1` 等脚本使用专用隔离 profile，验证方案回滚、词典导入导出与快照恢复、配置备份恢复、外观保存/取消和部署进度。
 - `test-import-zip.ps1` 生成方案压缩包夹具并验证 `.zip` 导入：扁平包、单层目录包、一级目录名与方案 id 不同、路径穿越成员、非压缩包、缺少方案定义，以及导入后暂存目录不残留。生成器是 `make-import-zip-fixtures.ps1`，不联网。

完整的前置构建步骤、验证用 profile 说明与脚本命令见 [`test/UI-verification/README.md`](test/UI-verification/README.md)。

### 手动发布

在 GitHub 的 **Actions → Windows release → Run workflow** 中选择要发布的分支或标签，然后填写以下输入：

| 输入 | 必填 | 说明 |
| --- | --- | --- |
| `version` | 是 | 发布版本号，例如 `v1.0.0` 或 `v1.0.0-rc.1`；接受可选的 `v` 或 `V` 前缀和 `-suffix` 后缀；手动输入的 `V` 会转为小写 `v` |
| `title` | 是 | 发布标题，1–200 个字符，不能包含控制字符 |
| `draft` | 否 | 默认 `false`；`true` 保存为草稿，`false` 直接发布 |

带 `-rc.1` 等后缀的版本会自动标为预发布。工作流会先校验版本和标题，再确认同名标签没有指向不同提交；然后调用 CI 构建、下载并校验安装包与符号包，最后创建 Release 并上传安装包、符号包和 `SHA256SUMS.txt`。手动运行时如果标签尚不存在，工作流会创建指向本次提交的标签。

[发布工作流](.github/workflows/release.yml) 也保留版本标签推送入口：推送 `vX.Y.Z` 或 `X.Y.Z` 标签会触发构建，并默认生成草稿。该入口的标题自动使用 `EndfieldIME <tag>`，版本号取自标签。

[CI 工作流](.github/workflows/ci.yml) 也可以单独手动运行；其中的 `release_tag` 输入是内部使用，普通 CI 构建留空即可。

### 授权与致谢

本项目沿用 GPLv3，完整文本见 [LICENSE.txt](LICENSE.txt)。

#### 輸入方案設計

- 【朙月拼音】系列及【八股文】詞典
  - 部分數據來源於 CC-CEDICT、Android 拼音、新酷音、opencc 等開源項目
  - 維護者：佛振、瑾昀
- 【注音／地球拼音】
  - 維護者：佛振、瑾昀
- 【倉頡五代】
  - 發明人：朱邦復先生
  - 碼表源自 www.chinesecj.com
  - 構詞碼表作者：惜緣

【五笔】【粵拼】【上海／蘇州吳語】【中古漢語拼音】【國際音標】等衆多方案不再以安裝包預裝形式提供。可由 [rime/plum](https://github.com/rime/plum) 下載安裝。

#### 程序設計

- [佛振](https://github.com/lotem)
- [鄒旭](https://github.com/zouxu09)
- [Xiangyan Sun](https://github.com/wishstudio)
- [Prcuvu](https://github.com/Prcuvu)
- [nameoverflow](https://github.com/nameoverflow)
- [fxliang](https://github.com/fxliang)
- [Azuk 443](https://github.com/determ1ne)

查看更多 [代碼貢獻者](https://github.com/rime/weasel/graphs/contributors)。

#### 美術

- 圖標設計／[Patricivs](https://github.com/Patricivs)
- 配色方案／Aben、P1461、Patricivs、skoj、佛振、五磅兔

#### 引用的開源軟件

- [Boost C++ Libraries](https://www.boost.org/)（Boost Software License）
- [curl](https://curl.se/)（MIT/X derivate license）
- [google-glog](https://github.com/google/glog)（BSD 3-Clause License）
- [Google Test](https://github.com/google/googletest)（BSD 3-Clause License）
- [LevelDB](https://github.com/google/leveldb)（BSD 3-Clause License）
- [librime](https://github.com/rime/librime)（BSD 3-Clause License）
- [marisa-trie](https://github.com/s-yata/marisa-trie)（BSD 2-Clause License, LGPL 2.1）
- [OpenCC / 開放中文轉換](https://github.com/BYVoid/OpenCC)（Apache License 2.0）
- [plum](https://github.com/rime/plum)（GNU Lesser General Public License v3.0）
- [WinSparkle](https://github.com/vslavik/winsparkle)（MIT License）
- [yaml-cpp](https://github.com/jbeder/yaml-cpp)（MIT License）
- [7-Zip](https://www.7-zip.org/)（GNU LGPLv2.1+ with unRAR restriction）

### 问题与反馈

- 發現 EndfieldIME 的程式問題，請到 [EndfieldIME Issues](https://github.com/Murchey/EndfieldIME/issues) 反饋。
- 歡迎提交 pull request：[EndfieldIME Pull Requests](https://github.com/Murchey/EndfieldIME/pulls)。
- Rime 輸入法（不限於 Windows 平臺）功能、使用方法與配置相關的問題，請反饋到 [rime/home Issues](https://github.com/rime/home/issues)。

技術交流，歡迎光臨 [Rime 代碼之家](https://github.com/rime/home)，或致信 Rime 開發者 <rimeime@gmail.com>。謝謝！
