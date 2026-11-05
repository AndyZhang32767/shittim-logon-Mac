# 应用图标

`AppIcon.ico` 从用户提供的 Windows 原版 `config.exe` 的 `RT_GROUP_ICON` / `RT_ICON` 资源中提取，保留 16、32、48、64、128、256 像素六种尺寸。`AppIcon.png` 是其中最大 256 × 256 图层的无损导出，用于 macOS 图标转换。

来源文件 SHA-256：`947bf41fef546e048d972d56d4cd99812980bd61744433f128e959e35e215246`。原 exe 不随仓库或 Release 分发。

本 fork 使用该原版图标替换此前生成的候选图标。图标属于原作品，其权利归原权利人；不将它声明为本 fork 原创作品，也不据上游源码 MIT 许可推定图标的许可。

构建与 Release 打包统一使用 `AppIcon.png`，通过系统 `sips` 和 `iconutil` 生成 `.icns`。大于 256 像素的尺寸为缩放生成，不增加原生细节。
