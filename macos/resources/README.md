# 应用图标

`AppIcon.png` 使用内置 imagegen 生成，已选定为 Shittim Logon Mac 应用图标。构建脚本使用系统 `sips` 生成各尺寸图像，再通过 `iconutil` 转换为 `.icns`；生成文件不提交到 Git。

提示词：macOS application icon, midnight blue rounded square, original luminous cyan hollow triangle floating above a glass tablet, delicate orbital halo and triangular particles, abstract nighttime classroom, frosted glass, crisp small-size silhouette, transparent outside tile, no text, no watermark, no existing game or Apple logo.

本地可在 `original-local/config-1.png` 放置有权使用的原版图标；构建时优先使用它。此目录被 Git 忽略，不随公开源码分发。当前提取的 `config-1.ico` 保留原始 16、32、48、64、128、256 像素图层；原版最大尺寸为 256，不具备原生 1024 像素细节。
