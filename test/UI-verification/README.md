# 原生界面验收

先构建 Release x64 解决方案，运行 scripts/release/Stage-BundledSchemas.ps1 准备 output/bundled-data，并准备 x64 Rime DLL，并设置 BOOST_ROOT。以下命令从仓库根目录运行。

```powershell
& test/UI-verification/build.cmd
& test/UI-verification/build-settings.cmd
powershell -NoProfile -ExecutionPolicy Bypass -File test/UI-verification/test-settings-interactions.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File test/UI-verification/test-install-progress.ps1
```

候选工具使用产品 Direct2D 渲染代码。可传入 `--dark`、`--horizontal`、`--font=14`、`--motion=0|1|2`。例如 `--motion=2 --capture=dist/ui-review/full` 记录入场关键帧，`--cancel-at=60` 模拟换选打断。取帧直接读取目标窗口。

设置测试使用输出目录的专用 profile，覆盖方案回滚、词典导入导出与快照恢复、配置备份清单及恢复，以及外观保存与取消。测试宿主的维护回调只运行隔离目录操作。

`settings_preview.exe <shared> <profile> --import-folder <folder> [expected-schema-id]` 直接走方案文件夹导入事务：导入、部署后列出可用方案；给出 expected-schema-id 时会继续勾选并应用该方案，验证导入的方案可以被添加。
