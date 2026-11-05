# Shittim Logon — macOS 移植

把 Windows 版 Shittim Logon（把登录界面背景换成实时渲染的 Spine 场景）移植到 macOS。

## 这个移植做了什么

原项目只有编译好的 Windows 二进制，源码只开放了 `adapter/`（把场景渲染成静态图的
纯逻辑层）。移植复用了这部分**未改动的**可移植代码，补上了 macOS 平台层：

| 原 Windows 部分 | macOS 实现 | 文件 |
|---|---|---|
| WIC（PNG 编解码） | CoreGraphics + ImageIO | `src/image.h` |
| spine 的 ANSI-code-page `fopen` 修正 | macOS 无代码页，直接 `fopen` + 严格读校验 | `src/spine_io.h` |
| D3D11 实时渲染 | **Metal**（运行时编译着色器，无需离线工具链） | `src/metal_renderer.h` |
| DirectWrite 时钟/日期 | **CoreText** | `src/clock.h`、`src/sprite_renderer.h` |
| 安全桌面覆盖层 + 凭据提供程序 | **ScreenSaver 屏保 bundle**（见下"平台限制"） | `src/saver/` |
| 场景分类、相机、字幕几何 | 原样复用 | `src/portable/` |

`src/portable/` 下的 `raster.h / scene.h / scenes.h / subtitle.h` 与原仓库逐字节一致，
只改了 `scenes.h` 里的场景表（原仓库是占位行，这里换成了这批资产真正的 9 个场景）。

## 构建与运行

工具链：Xcode Command Line Tools（或完整 Xcode），`make`。

```sh
cd macos
make            # 构建 render_still + .saver + 两个检查工具
make spine      # 首次构建必需：从源码编译 Spine 运行时
```

产物：

- `build/render_still` — 渲染单帧到 PNG（原 `render_still.exe` 的对应物）
- `build/ShittimLogon.saver` — 实时屏保 bundle
- `build/render_clock` — 离屏渲染完整一帧（场景 + 时钟 + 日期）到 PNG
- `build/metal_check` — Metal 与软件光栅化逐像素对比
- `build/saver_test` — 在普通窗口里托管 `.saver` 跑帧循环，打印帧率，**不需要锁屏**
- `build/saver_shot` — 托管已安装的 `.saver` 并从它的 CAMetalLayer 读回一帧到 PNG

### 用法

```sh
./build/render_still --list-scenes
./build/render_still --scene night_3 --out /tmp/room.png --width 1920 --height 1080
./build/render_clock ../assets night_3 /tmp/frame.png 1920 1080
./build/saver_test 5 /tmp/preview.png     # 窗口里跑 5 秒

make install                              # 安装 .saver 并设为锁屏屏保
make uninstall
./scripts/shittim-settings.sh scene night_3   # 固定场景
./scripts/shittim-settings.sh scene            # 回到按昼夜轮换
```

## 场景表

资产里有 9 个场景（`assets/thumb-day_*`、`thumb-night_*` 是它们的缩略图）。
按缩略图逐个渲染比对后有：

| 场景 | 房间 | Idle | 同伴 |
|---|---|---|---|
| night_1 | nighttime_2 | 00 | — |
| night_2 | nighttime_2 | 01 | — |
| night_3 | nighttime_2 | 01 | Plana（Idle_11） |
| night_4 | nighttime_2 | 03 | — |
| night_5 | nighttime_2 | 04 | — |
| day_1 | daytime_2 | 00 | Plana（Idle_11） |
| day_2 | daytime_2 | 02 | — |
| day_3 | daytime_2 | 03 | — |
| day_4 | daytime_2 | 01 | — |

昼夜判定沿用原规则：06:00–18:00 用白天的场景，其余用夜晚的。

## 已验证

- **Spine 4.2 运行时能完整解析这批资产**（4.2.33 格式）：夜晚教室 598 骨 381 槽，
  白天 362 骨 297 槽，各 20 个动画。
- **角色/场景分离**：`scene::classify` 的骨骼归属规则在这批资产上工作正常——把
  Arona 和 Plana 从背景里正确分离出来（否则会出现"两个她"或"她走了椅子还留着"）。
- **Metal ≡ 软件光栅化**：9 个场景逐一对比，平均差 0.014–0.019/255，最大差 ≤3（极少数
  抗锯齿边缘像素）。这条是原项目对两个渲染器的验收标准（"零像素平移，中位差 1/255"），
  移植达到了同等水平。
- **端到端**：`saver_shot` 在本机（锁屏状态下）托管已安装的 `.saver`，跑帧循环，再从它的
  CAMetalLayer 读回真实帧——教室、Arona、Plana、时钟、日期全部正确显示。这条不依赖
  窗口服务器截图（锁屏时截不到），也不依赖解锁。
- **性能**：1920×1080 约 42 fps，3024×1964（本机原生）约 40 fps。场景是几百个
  draw call，瓶颈在每帧重建顶点缓冲，够锁屏用。

自查与独立复查中修复的缺陷（都会在真实使用中显现，但不必然在单帧测试里）：
- `engine::Scene` 的析构顺序：原为 `~Scene(){ delete data; }`，在 `skeleton` 仍持有
  `SkeletonData*` 时先释放了 data。改为显式按构造逆序释放。
- 相机只在加载时按当时尺寸计算，而绘制用实时 `drawableSize`——屏保引擎先以预览尺寸
  加载再放大到全屏时，构图会按错误宽高比裁切。改为每帧按实时尺寸重算 `roomViewport`。
- 时钟字体尺寸只在"分钟/日期变化"时重算，尺寸变化后钟面会保持旧字号。加入高度变化触发。
- `sprite::Renderer` 只有一个纹理槽，时钟和日期尺寸不同会每帧互相驱逐。改为各自持有纹理。

## 平台限制：为什么"替换锁屏"在 macOS 上只能用屏保

这是移植中最重要、也必须说清楚的一点。

Windows 版画在登录界面的**安全桌面**上（复制 winlogon 令牌、`CreateProcessAsUser`
到 `WinSta0\Winlogon`，画 DirectComposition 视觉）。**macOS 没有等价机制**：登录窗口
（loginwindow）的界面不向第三方进程开放绘制，Apple 也不提供在锁屏上叠窗口的 API。

macOS 上唯一受支持、能在屏幕闲置时显示动态内容的地方是**屏保（Screen Saver）**，
所以移植的实时目标是一个 `.saver` bundle —— 这与原项目"屏保/锁屏二合一"的定位一致：
Windows 上它替换登录界面，macOS 上它是锁屏前的屏保。

**在本机（macOS 26 / Tahoe）实测到的行为**：锁屏约 55 分钟期间，系统只运行了
`WallpaperAgent`，**没有**运行 `ScreenSaverEngine`——也就是说这代系统的锁屏直接显示
“墙纸”，闲置时不自动进屏保。因此 `.saver` 会出现在：
- 系统设置 → 屏保的预览，以及手动"开始屏保"时；
- 屏幕闲置到屏保时间后（如果在"锁定屏幕"里开了屏保）。

而**不会**出现在"已锁定但未进入屏保"的那一刻，那由系统的墙纸/锁屏服务绘制，第三方无法
改写。这是 macOS 26 的系统行为，不是本移植的缺陷。

`scripts/install.sh` 把 `.saver` 装进 `~/Library/Screen Savers/` 并把
`com.apple.screensaver` 指向它，`saver_shot`/`saver_test` 可在不解锁的情况下验证它
能被正确加载并渲染。

## 没移植的部分

原产品的这些功能在 Windows 上依赖系统专有机制，macOS 上要么没有对应物，要么超出
本次"完整移植渲染与场景"的范围：

- **凭据提供程序 / 安全桌面输入隔离**：Windows 特有。macOS 锁屏的密码框由系统独占，
  第三方屏保天然不接收输入，不需要原版的"切窗口区域让出点击"那一整套。
- **凭据场景（点击唤醒时角色登场）**：依赖 Windows 的输入桌面切换事件；macOS 屏保
  没有对等的"有人到来"信号。当前屏保是持续动画，不做"到访才登场"的编排。
- **语音 / 字幕 / BGM**：资产里有录音，但屏保里播放音频需要额外的系统权限与调度，
  本版未接。
- **安装向导、`scenes.txt` 配置格式、日志导出**：改用 `shittim-settings.sh` 和
  macOS 的 defaults 域，功能子集见脚本 `usage`。

## 许可

- 本项目新增代码（`src/` 里除 `portable/` 外的部分）：沿用原仓库 MIT（见
  `LICENSE-shittim.txt`）。
- `src/portable/`：原仓库代码，MIT。
- `third_party/spine-cpp/`：Spine Runtimes，Esoteric Software 许可，见其 `LICENSE`。
  使用它需要你自己的 Spine 授权。
- **资产（`assets/`）不属于本仓库**，版权归各自权利人；本移植只做技术演示，
  不随移植分发任何资产。
