# EndfieldIME · 终末地输入法

基于 [小狼毫 Weasel](https://github.com/rime/weasel) 与 [Rime](https://rime.im/) 的 Windows 输入法，按 endfield-ui 规范设计候选窗，不使用游戏素材。项目沿用 GPLv3，原项目致谢见下文。

[下载 EndfieldIME](https://github.com/Murchey/EndfieldIME/releases) · [Windows CI](https://github.com/Murchey/EndfieldIME/actions/workflows/ci.yml)

## 开始使用

- **方案数据目录**：首次安装优先使用「文档\EndfieldIME」。不可用时可选 AppData 默认目录或自选位置。安装后可在「高级与兼容」更换目录，原目录会保留。
- **输入与候选**：行内预编辑与候选纯文字高亮默认开启，可在设置页关闭或自选高亮颜色；每页默认 7 个候选，并可设置 1–9 或恢复跟随方案。候选词间距默认 10 个逻辑像素，可在「输入与候选」中调整为 0–40，随屏幕 DPI 缩放。支持导入 TTF/OTF 候选字体，不会安装到系统。密码框保持安全，不显示输入编码。
- **输入统计**：右键任务栏 EndfieldIME 图标打开「输入统计」。显示按日及总计上屏字符、60 秒窗口峰值输入速度、活跃输入期间的平均速度和退格/删除键占比。仅存这些聚合数字与时长，不储存按键、输入内容、应用名或窗口标题。统计文件随用户数据目录迁移。
- **外观与动效**：支持浅色、深色、跟随 Windows、经典外观及双角等高线。候选入场动效可关闭、设为轻量或完整，并遵循 Windows 动画设置。
- **与小狼毫并存**：使用独立的输入法注册和数据目录，不会自动迁移原版小狼毫的配置或词库。
- **内置桌面方案**：雾凇拼音（RIME_ICE）全拼、自然码／智能ABC／微软／搜狗／小鹤／紫光／拼音加加双拼，以及极点五笔86。安装时选择方案，默认使用暗色横排候选。雾凇九键和生僻字注释已关闭，生僻字词库保留。
- **方案和词典**：管理中心支持本地 YAML 方案导入及选择性配置备份、导出和恢复。用户词库不包含在配置备份中，词条交换、词库快照和恢复请使用「用户词典管理」。原有 Rime 同步、重新部署和高级设置入口保留。
- **检查更新**打开本项目的 Releases。当前没有 EndfieldIME 签名更新源，不使用小狼毫的自动更新源。

## 打包与版本号

**手动改版本号请编辑仓库根目录的 [VERSION](<VERSION#L1>)**，只写一行数字版本，例如 `0.18.0`。显式指定的发布标签优先于该文件。

安装 VS 2022 C++ Build Tools（含 x86/x64、ARM、ARM64、ARM64EC 编译工具及 ATL）、Windows SDK、Git for Windows、NuGet CLI 和 NSIS 后，在普通命令提示符中执行。脚本会自动加载 VS 开发环境。

```bat
build_release.bat
build_release.bat -Tag v0.18.0
```

默认使用 MSBuild，安装 xmake 后可指定 `-Builder xmake`。产物位于项目根目录的 `dist/<version>/`，包含安装包、调试符号压缩包和 SHA-256 校验清单。未指定标签时，目录名附带当前 Git 提交短哈希。xmake 构建的文件名和校验清单使用 `-xmake` 后缀。

网络受限时可用 `-GitHubProxy https://v6.gh-proxy.org` 让 Git 子模块与 Rime 下载走代理；`-BoostUrl <url>` 可指定 Boost 1.84 的 `.7z` 下载地址。`-PrebuiltWinSparkle` 复用仓库自带的 WinSparkle 二进制并校验固定提交的许可证，CI 默认仍从源码构建。

若默认 Windows SDK 为 10.0.26100，32 位 ARM 编译会失败；请设置 `set SDKVER=10.0.19041.0`（或 10.0.22621.0）后重试。Boost 源码建议放在短路径（如 `C:\b`）并通过 `BOOST_ROOT` 指向它，以避开 b2 的长路径限制。

在 GitHub 的 **Actions → Windows release → Run workflow** 中选择要发布的分支或标签，填写版本号（如 `v0.18.0`）和发布标题即可构建并发布。勾选“保存为草稿”可先生成草稿。带 `-rc.1` 等后缀的版本自动标为预发布。安装包、符号包和 SHA-256 清单随 Release 上传，新版本标签指向本次选择的提交。

[发布工作流](<.github/workflows/release.yml>) 也保留版本标签推送入口，该入口继续生成草稿。[CI](<.github/workflows/ci.yml>) 可单独手动构建。

## 使用与配置

在文本框内切换到 EndfieldIME，按 F4 打开当前输入方案的菜单和设置。需要更改配置时，从管理中心打开用户目录，编辑完成后选择「重新部署」。

更多信息见 [Rime 定制指南](https://github.com/rime/home/wiki/CustomizationGuide) 和 [Weasel Wiki](https://github.com/rime/weasel/wiki)。


致謝
----

### 輸入方案設計：

  * 【朙月拼音】系列及【八股文】詞典
    - 部分數據來源於 CC-CEDICT、Android 拼音、新酷音、opencc 等開源項目
    - 維護者：佛振、瑾昀
  * 【注音／地球拼音】
    - 維護者：佛振、瑾昀
  * 【倉頡五代】
    - 發明人：朱邦復先生
    - 碼表源自 www.chinesecj.com
    - 構詞碼表作者：惜緣

  【五笔】【粵拼】【上海／蘇州吳語】【中古漢語拼音】【國際音標】等衆多方案
  不再以安裝包預裝形式提供。可由 <https://github.com/rime/plum> 下載安裝。

### 程序設計：

  * [佛振](https://github.com/lotem)
  * [鄒旭](https://github.com/zouxu09)
  * [Xiangyan Sun](https://github.com/wishstudio)
  * [Prcuvu](https://github.com/Prcuvu)
  * [nameoverflow](https://github.com/nameoverflow)
  * [fxliang](https://github.com/fxliang)
  * [Azuk 443](https://github.com/determ1ne)

  查看更多 [代碼貢獻者](https://github.com/rime/weasel/graphs/contributors)

### 美術：

  * 圖標設計／[Patricivs](https://github.com/Patricivs)
  * 配色方案／Aben、P1461、Patricivs、skoj、佛振、五磅兔

### 本品引用了以下開源軟件：

  * [Boost C++ Libraries](http://www.boost.org/) (Boost Software License)
  * [curl](https://curl.haxx.se/) (MIT/X derivate license)
  * [google-glog](https://github.com/google/glog) (BSD 3-Clause License)
  * [Google Test](https://github.com/google/googletest) (BSD 3-Clause License)
  * [LevelDB](https://github.com/google/leveldb) (BSD 3-Clause License)
  * [librime](https://github.com/rime/librime) (BSD 3-Clause License)
  * [marisa-trie](https://github.com/s-yata/marisa-trie) (BSD 2-Clause License, LGPL 2.1)
  * [OpenCC / 開放中文轉換](https://github.com/BYVoid/OpenCC) (Apache License 2.0)
  * [plum](https://github.com/rime/plum) (GNU Lesser General Public License v3.0)
  * [WinSparkle](https://github.com/vslavik/winsparkle) (MIT License)
  * [yaml-cpp](https://github.com/jbeder/yaml-cpp) (MIT License)
  * [7-Zip](https://www.7-zip.org) (GNU LGPLv2.1+ with unRAR restriction)

問題與反饋
----------

發現程序有 bug，請到 GitHub 反饋
<https://github.com/rime/weasel/issues>

歡迎提交 pull request
<https://github.com/rime/weasel/pulls>

Rime 輸入法（不限於 Windows 平臺）功能、使用方法與配置相關的問題，請反饋到
<https://github.com/rime/home/issues>

聯繫方式
--------

技術交流，歡迎光臨 [Rime 代碼之家](https://github.com/rime/home)，或致信 Rime 開發者 <rimeime@gmail.com>

謝謝！
