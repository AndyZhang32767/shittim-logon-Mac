# Shittim Logon · macOS

项目主页：[AndyZhang32767/shittim-logon-Mac](https://github.com/AndyZhang32767/shittim-logon-Mac)。问题反馈请提交到本 fork 的 [Issues](https://github.com/AndyZhang32767/shittim-logon-Mac/issues)。

基于 [helloyork/shittim-logon](https://github.com/helloyork/shittim-logon/tree/main) 的 macOS 移植 fork，使用 Spine 与 Metal 实时渲染场景，提供菜单栏应用、场景预览、屏保和实验性的锁屏墙纸扩展。

上游面向 Windows 11，公开的是概念与适配器，而不是完整可构建的 Windows 产品。本 fork 复用其相机、场景分类、软件光栅化等逻辑，并实现 macOS 平台层；它不是上游的官方 macOS 发行版。

## 当前状态

- 已实现：Metal 实时渲染、9 个昼夜场景、角色动画、时钟与日期、原生设置窗口、场景自动选择，以及语音和背景音乐控制。
- 已提供：`.saver` 屏保、ExtensionKit 墙纸扩展及启用、状态检查、恢复脚本。
- 已验证：本地重新构建、签名检查、静帧输出、Metal 与软件渲染比对、扩展同源渲染器的窗口预览。
- **尚未在本轮完成真实系统锁屏接管验证。构建与预览成功，不代表锁屏功能已通过验收。**

最近一次本机验证中，`night_3` 预览以 2560 × 1440 输出运行约 105 FPS；960 × 540 的 Metal / 软件渲染平均通道误差约为 0.015/255。这些是单机结果，不是性能承诺。

## 环境要求

- macOS 26 或更高版本（锁屏宿主与扩展的最低构建目标）。
- Apple Silicon；Spine 静态库需通过 `make -C macos spine` 本地生成。其他架构需要自行重建并验证。
- 完整 Xcode，用于构建 ExtensionKit 扩展；基础渲染工具使用 Clang、Make 和 macOS SDK。
- Python 3，用于锁屏配置脚本。
- 与场景表匹配的 Spine 4.2 素材，以及相应的素材和第三方组件使用授权。

公开源码与 Release 不包含游戏素材、音频、字体、原版 Windows 程序或反编译输出。请自行将有权使用的素材放入仓库根目录 `assets/`；现有本地工作副本可能已包含这些文件。Spine 运行时适用独立许可，详见 [NOTICE.md](NOTICE.md)。

## 快速开始

以下命令均从仓库根目录执行。

### 1. 构建

```sh
# 首次构建：编译第三方运行时（静态库不提交）
make -C macos spine

# 静帧工具、屏保和渲染检查工具
make -C macos

# 锁屏扩展、菜单栏应用和实时预览程序
./macos/lockscreen/scripts/build.sh
```

如缺少当前架构的 Spine 静态库，先执行：

```sh
make -C macos spine
```

主要产物：

| 路径 | 用途 |
| --- | --- |
| `macos/build/render_still` | 软件渲染单帧 PNG |
| `macos/build/ShittimLogon.saver` | 屏保 bundle |
| `macos/build/metal_check` | Metal 与软件渲染比对 |
| `macos/build/render_clock` | 离屏输出场景、时钟与日期 |
| `macos/lockscreen/build/ShittimLockScreen.app` | 菜单栏宿主应用，内含墙纸扩展与预览程序 |

### 2. 先运行预览

```sh
./macos/lockscreen/build/ShittimLockScreen.app/Contents/MacOS/ShittimPreview \
  night_3 --assets "$PWD/assets" --window 960x540 \
  --seconds 2 --out /tmp/shittim-preview.png
```

该命令打开短时窗口并保存渲染结果，不修改系统墙纸配置。预览程序支持 `--assets`、`--window`、`--seconds` 和 `--out`；省略时长时默认短时运行。

对照 Windows 原版的两个阶段（房间 → 前景角色、粒子与字幕）可用扩展同源预览：

```sh
bash macos/lockscreen/scripts/build-phase-preview.sh
./macos/lockscreen/build/ShittimPhasePreview --root "$PWD" --scene night_5 \
  --transition 7 --seconds 12 --capture-directory /tmp/shittim-phases
```

它不修改系统壁纸，也不绘制原生密码框。粒子逆向地址、参数、场景映射和字幕来源见 [移植依据](macos/lockscreen/docs/original-particles.md)。

启动卡顿的定位、优化与测量范围见 [启动耗时排查](macos/lockscreen/docs/startup-profile.md)。

启动菜单栏应用：

```sh
open ./macos/lockscreen/build/ShittimLockScreen.app
```

从菜单打开「设置…」（⌘,）或「实时预览」。设置按照原版配置程序的页面结构重写，包含场景、声音、显示与登录、系统、关于五个主栏目，以及时段编辑、字幕外观、高级设置、疑难解答四个详情页。可拖动 24 小时时段条、选择场景、为时段导入音乐，并调整字幕外观和帧率。详见[原版分析与移植说明](macos/lockscreen/docs/windows-config/README.md)。

从构建目录运行时，应用会读取仓库内的 `assets/`。也可以将构建后的应用安装到 `/Applications`。安装后，应用从 `~/Library/Application Support/ShittimLogon/LockScreenExchange/assets/` 读取本地素材。

### 3. 实验性锁屏功能

锁屏实现使用 `com.apple.wallpaper` 扩展点、私有墙纸协议和远程图层上下文。系统升级可能影响兼容性；它只负责背景渲染，密码输入与身份验证仍由系统处理。

菜单栏提供「锁屏时自动启用动画」和「恢复原锁屏」。当前自动模式会在锁定时临时切换桌面墙纸提供方，并在解锁后尝试恢复；它也需要真实锁屏验证。

也可手动测试 Idle 一侧的配置：

```sh
# 查看扩展注册与墙纸提供方
./macos/lockscreen/scripts/shittim-lockscreen.sh status

# 发布场景、注册扩展、修改 Idle 配置并重载 WallpaperAgent
./macos/lockscreen/scripts/shittim-lockscreen.sh enable night_3

# 随后按 Control + Command + Q 锁定屏幕，检查实际效果
```

恢复原配置：

```sh
./macos/lockscreen/scripts/shittim-lockscreen.sh disable
```

启用脚本会记录本轮修改前的选项。恢复时仅还原仍指向本扩展的条目，避免覆盖后来选择的其他墙纸提供方。再次启用时会先恢复已有记录，再应用新的场景；也可以手动 `disable` 后再 `enable`。

用户配置与恢复记录位于：

```text
~/Library/Application Support/ShittimLogon/
  LockScreenExchange/   场景配置、偏好与运行素材
  StoreBackup/          本轮墙纸选项恢复记录
```

与 WallpaperMachine 1.17.0 一起使用时，可继续播放它的桌面动画，并关闭它的实验性「锁定屏幕」开关。Shittim 仅在锁定期间接管 macOS 的原生墙纸选择，解锁后恢复原选择。可用 `status` 查看墙纸提供方、WallpaperMachine 锁屏开关及恢复记录。

在 Shittim 的设置窗口或菜单栏菜单中，按 Command + Q 可退出。退出前会恢复有记录的 Shittim 墙纸切换。若 `status` 提示仍有条目指向 Shittim 且缺少恢复记录，可选「恢复原锁屏」从历史备份找回原墙纸。历史备份不可用时，可在「系统设置 → 墙纸」为受影响的桌面重新选择墙纸。

## 传统屏保

```sh
make -C macos install

# 可选：指定场景
./macos/scripts/shittim-settings.sh scene night_3

# 卸载屏保
make -C macos uninstall
```

`.saver` 与墙纸扩展是两条不同的运行路径。安装屏保不等于启用锁屏扩展；锁屏是否运行传统屏保取决于系统版本与设置。

## 场景与渲染检查

可用场景为 `day_1` 至 `day_4`、`night_1` 至 `night_5`。自动模式默认以本地时间 06:00–18:00 为白天，其余为夜晚，从启用的场景中随机选择；可在设置中添加、拆分和调整时段，并为每个时段选择场景；旧版昼夜配置仍可读取。

```sh
# 列出场景
./macos/build/render_still --list-scenes

# 渲染静帧；显式指定素材路径，避免受当前工作目录影响
./macos/build/render_still --assets ./assets --scene night_3 \
  --out /tmp/shittim-still.png --width 1920 --height 1080

# 比较 GPU 和软件渲染输出
./macos/build/metal_check ./assets night_3 960 540
```

实时渲染与静帧共享相机和场景逻辑，按画面比例等比覆盖。核心代码使用 Spine 骨骼层级区分角色与房间，避免将角色同时烘焙进背景并再次实时绘制。

## 目录结构

```text
macos/
  src/                 场景引擎、Metal 渲染、时钟和屏保
    portable/          基于上游 adapter 的可移植逻辑
  lockscreen/          ExtensionKit 扩展、菜单栏应用、设置与预览
  scripts/             传统屏保安装、卸载和配置
  tools/               渲染比对、截图和屏保测试工具
  third_party/         Spine C++ 运行时源码
  lib/                 Spine 静态库
  build/               基础构建产物
assets/                场景、贴图、字体、音频与缩略图
```

本地原版参考文件、素材、生成截图与构建输出不纳入 Git。`adapter/` 保留上游原始适配器以保留来源历史，实际 macOS 构建使用 `macos/`。

## 源码包与应用包

GitHub 的源码归档提供 `.zip` 和 `.tar.gz`；均不含游戏素材、原版程序或本地构建输出。下载源码后先准备授权素材，再按上面的步骤构建。

`.app` 产物为 `macos/lockscreen/build/ShittimLockScreen.app`。当前构建内含运行脚本，可放回源码的构建目录，也可安装到 `/Applications`，并在上文对应路径准备本地素材。旧版 ZIP 若缺少内置脚本，请放回同版本源码的构建目录。应用采用本地 ad-hoc 签名，未经过 Developer ID 公证。

维护者可执行 `macos/scripts/package-release.sh <版本号> [源码引用]` 生成源码 ZIP、源码 tar.gz 与应用 ZIP。源码默认来自 Git 的 HEAD，也可指定与构建对应的 Git 快照。打包时会检查应用签名并排除素材缩略图。

## 排查问题

- **找不到 atlas 或场景加载失败**：确认 `assets/` 内容完整，并向命令传入正确的 `--assets` 路径。
- **缺少 Spine 静态库**：执行 `make -C macos spine` 后重新构建。
- **预览正常但锁屏不显示**：先运行 `status`，核对扩展注册和提供方；预览成功只能证明渲染路径可用。
- **需要恢复原墙纸**：运行 `shittim-lockscreen.sh disable`。恢复失败时保留 `StoreBackup/`，供重试使用。

查看扩展统一日志：

```sh
log stream --style compact \
  --predicate 'subsystem == "dev.shittim.logon.lockscreen"'
```

## 来源与许可

- 上游：[helloyork/shittim-logon · main](https://github.com/helloyork/shittim-logon/tree/main)。本 fork 基于其公开适配代码实现 macOS 平台层，上游公开代码采用 MIT 许可。
- 本项目自身代码的 MIT 文本见 [LICENSE](LICENSE)。该许可不授予游戏素材、音频或第三方组件的权利。
- Spine Runtimes 适用其独立许可，见 [SPINE-LICENSE.txt](SPINE-LICENSE.txt) 及 `macos/third_party/spine-cpp/` 内的许可文件；使用前应确认满足其授权要求。
- 本 fork 的署名和第三方许可范围见 [NOTICE.md](NOTICE.md)。自行导入的字体和素材必须附带其自身许可。
- Windows 发行程序与游戏素材不受本 fork 的 MIT 许可覆盖；它们及提取数据不随源码或 Release 分发。
- 锁屏实现参考 WallpaperMachine 的扩展方案；私有协议桥接参考 [kageroumado/phosphene](https://github.com/kageroumado/phosphene)。具体来源声明以代码与随附许可为准。

角色、场景、录音等素材的权利归各自权利人。本 fork 不代表相关游戏开发商、发行商或上游作者的官方产品，也不授予重新打包分发这些素材的权利。
