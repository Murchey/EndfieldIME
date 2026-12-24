# EndfieldIME for MacOS

为 `鼠须管 1.x` 版本提供了该主题的安装、配置或卸载工具

## 项目依赖

1. **鼠须管输入法**：RIME 的 MacOS 版本，可通过 Homebrew 安装 / [下载官方安装包](https://github.com/rime/squirrel/releases)

    ```bash
    brew install --cask squirrel-app # homebrew
    ```

2. [Optional] **[雾凇拼音](https://github.com/iDvel/rime-ice)** 输入方案：仅 “拼音注释” 选项需要

3. [Optional] **鸿蒙黑体 (Harmony Sans SC - Regular)**：请从 [官方途径](https://developer.huawei.com/consumer/cn/design/resource-V1/) 下载，安装 `HarmonyOS_Sans_SC/HarmonyOS_Sans_SC_Regular.ttf` 即可

## 效果预览

以下为 `鼠须管 v1.1.2` 在 `MacOS27.3` 下的实机截图（懒得裁黑边了 orz）

| 深色 | 浅色 |
| :-: | :-: |
| <img src="./imgs/dark.png"/>|<img src="./imgs/light.png"/>|
| <img src="./imgs/dark_stacked.png"/>|<img src="./imgs/light_stacked.png"/>|


## 主题安装

### a) 自动安装

- 在项目根路径执行以下命令，即可启动本项目提供的配置管理器：

  ```sh
  ./macos/install.sh
  ```

  ![TUI](./imgs/TUI.png)

1. **首次安装主题**

    - **未安装**「鼠须管」输入法：可使用 `[I]` 指令通过 homebrew 进行安装，或根据 「项目依赖」中的说明进行手动安装

    - **已安装**「鼠须管」输入法：将直接进入如上图所示的菜单

    > 脚本 **不会** 自动安装 「雾凇拼音」与 「Harmony Sans SC 字体」

2. **配置项**：默认采用 「深色 - 横排」布局，你可以通过菜单进行调整

    - 指定选项：你可以通过 ↑ / ↓ 滚动选项，或直接键入数字进行选中
    - 切换配置：通过 ← / → 循环切换，再按 Enter 选定 / Esc 取消编辑
    - 退出：键入 `Q` 将退出程序，**所有更新将被自动保存**

3. **卸载主题**：键入 `U` 命令即可（不会进行二次确认）

    - 卸载主题 **不会** 移除「鼠须管」输入法、输入方案和字体

    - 您原本的主题文件会备份至 `~/Library/Application Support/EndfieldIME/backups/`，卸载命令将使用该备份恢复您之前使用的主题

### b) 手动安装

1. **添加主题文件**：将 [lib/endfield.yaml](lib/endfield.yaml) 复制到 `~/Library/Rime/endfield.yaml`

2. **启用主题**：编辑文件 `~/Library/Rime/squirrel.custom.yaml`

    - 若不存在，创建文件并粘贴以下片段
    - 若已存在，则仅修改以下四个配置项（默认为 “深色横排” 方案）

    ```yaml
    patch:
      "preset_color_schemes/endfield_dark":
        __include: endfield:/endfield_dark
      "preset_color_schemes/endfield_light":
        __include: endfield:/endfield_light
      "style/color_scheme": endfield_dark
      "style/color_scheme_dark": endfield_dark
    ```

3. **可选项**

    - 配色方案

        ```yaml
        # 1 - 深色
        "style/color_scheme": endfield_dark
        "style/color_scheme_dark": endfield_dark

        # 2 - 浅色
        "style/color_scheme": endfield_light
        "style/color_scheme_dark": endfield_light

        # 3 - 跟随系统
        "style/color_scheme": endfield_light
        "style/color_scheme_dark": endfield_dark
        ```

    - 排列方式

        ```yaml
        # 1 - 横排
        "preset_color_schemes/endfield_dark":
          __include: endfield:/endfield_dark
        "preset_color_schemes/endfield_light":
          __include: endfield:/endfield_light

        # 2 - 纵排
        "preset_color_schemes/endfield_dark":
          __include: endfield:/endfield_dark_stacked
        "preset_color_schemes/endfield_light":
          __include: endfield:/endfield_light_stacked
        ```

    - 拼音注释（仅采用 “雾凇拼音” 方案时）

      ```yaml
      patch:
        "translator/keep_comments": true # 为 false 时关闭
      ```

⚠️ **注意：保存后需要在鼠须管菜单中选择 “重新部署” 进行刷新**


## 文件结构

```text
macos/
├── README.md          # 安装、配置与卸载说明
├── install.sh         # 安装器启动入口
├── imgs/              # README 配图
└── lib/
    ├── endfield.yaml  # 主题文件
    ├── install.rb     # 检测依赖完整性、应用设置
    ├── profile.rb     # 配置管理
    └── terminal.rb    # 绘制终端菜单
```
