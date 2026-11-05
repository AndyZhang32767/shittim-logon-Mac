# 来源、署名与许可范围

本仓库为 [AndyZhang32767/shittim-logon-Mac](https://github.com/AndyZhang32767/shittim-logon-Mac)，基于 [helloyork/shittim-logon](https://github.com/helloyork/shittim-logon/tree/main) 的 macOS fork，并非上游的官方 macOS 产品。

## 项目源码

上游公开适配器及本 fork 新增的 macOS 平台源码适用根目录 [LICENSE](LICENSE) 中的 MIT 许可。保留上游 Copyright (c) 2026 shittim-logon contributors 署名；macOS 修改署名为 AndyZhang32767 and macOS fork contributors。原始适配器保留在 `adapter/`；移植后的实现位于 `macos/src/portable/`。上游原始许可与范围说明另保留于 `macos/reference/upstream/`。

MIT 不覆盖下列第三方组件、游戏素材或 Windows 发行程序，也不代表相应权利人授权。

## Spine Runtimes

`macos/third_party/spine-cpp/` 为 Esoteric Software LLC 的第三方运行时，适用其独立的 [Spine Runtimes License Agreement](macos/third_party/spine-cpp/LICENSE)，另保留 [SPINE-LICENSE.txt](SPINE-LICENSE.txt)。此目录不适用本项目 MIT 许可。使用、修改和分发时须遵守其中的授权条件；本仓库不向使用者授予 Spine Editor 授权。

## 素材和原 Windows 发行版

游戏角色、场景、骨骼、贴图、录音、音乐、字体及其截图权利归各自权利人。`assets/`、场景缩略图、原版 `.exe`、反编译伪代码和提取数据仅供本地研究，不纳入本仓库的源码提交或 Release。使用者须自行准备有权使用的素材，并保留素材及字体各自的许可文件。

根目录本地保留的 `LICENSE.txt`、`NOTICE.txt` 是 Windows 发行资料，不是本 fork 的根许可证，也不随源码再分发。原版发行条款不得用本项目 MIT 许可替代。

## 其他参考

锁屏方案参考 WallpaperMachine；私有协议桥接参考 [kageroumado/phosphene](https://github.com/kageroumado/phosphene)。这些参考不意味着其作者参与或认可本项目。具体第三方代码以文件内声明及其许可为准。

`macos/resources/AppIcon.ico` 与 `AppIcon.png` 来自用户提供的原版 `config.exe` 内嵌图标，作为本 fork 的应用图标随源码与应用包保留。图标权利归原权利人，不将其声明为本 fork 原创作品或 MIT 授权内容；提取来源与校验值见 [图标来源说明](macos/resources/README.md)。

本项目与任何游戏开发商、发行商或素材权利人无关联，未获其背书。涉及来源或权利问题，请通过本 fork 的 GitHub Issues 联系维护者。
