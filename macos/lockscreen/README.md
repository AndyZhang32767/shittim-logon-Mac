# Shittim Logon — 锁屏替换（ExtensionKit）

按 **WallpaperMachine** 的实现方法接管 macOS 26 的锁屏：一个 `com.apple.wallpaper`
扩展点的 ExtensionKit 扩展，由系统墙纸服务（WallpaperAgent）通过 XPC 调起，扩展
创建一个远程 `CAContext`，把 Metal 图层挂上去并交回 `contextId`，系统把它合成为锁屏墙纸。
渲染的是本项目已有的 Spine 场景（与 `.saver`、`render_still` 同一条渲染路径）。

## 为什么这条路能成

之前用 `.saver` 屏保时实测：macOS 26 锁屏不运行第三方屏保。WallpaperMachine 的源码
揭示了正确的扩展点：**不是 `com.apple.screensaver`，而是 `com.apple.wallpaper`**。
此前本机的墙纸存储曾使用 `app.wallpapermachine.wallpaper-extension` 提供方。当前状态用下文的 `status` 检查。

## 结构

```
lockscreen/
  src/
    ScenePresenter.h/.mm       把已有 Spine+Metal 引擎包成 ObjC++ 渲染器
    WallpaperExtensionBridge.h  私有 CAContext + XPC 协议声明
    WallpaperRuntime.swift      日志、交换目录、配置读取、私有 reply 装箱
    ShittimWallpaperExtension.swift  @main 扩展 + XPC handler + 表面控制器
    Info.plist                  EXExtensionPointIdentifier = com.apple.wallpaper
  tools/preview_main.mm        全屏/窗口预览同一渲染器，不碰墙纸存储
  scripts/
    build.sh                     构建 + ad-hoc 签名 .appex 和宿主 App
    shittim-lockscreen.sh        enable [scene] / disable / status
    wallpaper-store.py           仅修改 Idle 并记录本轮回滚
    reload-wallpaper-agent.sh    SIGTERM 让 WallpaperAgent 重读墙纸存储
    stop-wallpapermachine.sh     停止/恢复 WallpaperMachine（需你同意）
```

## 构建

```sh
(cd macos && make spine)      # 若 lib/arm64/libspine-cpp.a 已存在可跳过
cd macos/lockscreen
./scripts/build.sh            # -> build/ShittimLockScreen.app + 内嵌 .appex
./build/preview night_3       # 在全屏窗口里跑同一渲染器验证（不需要锁屏）
```

`preview` 用 `--window WxH --seconds N --out png`；`--out` 走的是离屏读回，
和锁屏扩展在系统里画的是同一份像素。

## 启用

```sh
./scripts/shittim-lockscreen.sh enable night_3
# 锁定屏幕（Ctrl-Cmd-Q）查看
./scripts/shittim-lockscreen.sh status
./scripts/shittim-lockscreen.sh disable      # 恢复本轮修改的锁屏选项
```

每次启用都会记录当前锁屏选项（`StoreBackup/ActiveIdle.plist`）。停用时只恢复仍指向
本扩展的条目；桌面设置和后来切换到其他提供方的条目会保留。更换场景前先停用。
手动选择「恢复原锁屏」时，如果当前恢复记录缺失，可从历史备份
`StoreBackup/Index.plist` 找回仍由 Shittim 提供的条目。之后切换过的墙纸选择会保留。

WallpaperMachine 1.17.0 通过独立窗口播放桌面动画。它的实验性「锁定屏幕」关闭时，
Shittim 的锁屏自动模式可临时接管原生 `Desktop` 选择，解锁后恢复。WallpaperMachine
作为屏保提供方时仍保有 `Idle` 选择。
锁屏验证时可用 `log stream --predicate 'subsystem == "dev.shittim.logon.lockscreen"'` 查看统一日志。

## 分辨率处理

- 扩展从 `acquire` 请求里读 `destination.size`（点）与 `scaleFactor`（标度），
  `CAMetalLayer.drawableSize = size × scale`，即系统给该显示器的物理像素。
- **每帧**按实时 `drawableSize` 重算相机 `scene::roomViewport(w,h)`（等比覆盖，
  与原 Windows 实现同一规则），所以 Retina、外接显示器、分辨率切换都不会拉伸或裁错。
- 扩展优先按 `displayID` 选场景；启用脚本发布默认场景，供没有专属配置的显示器使用。
- 时钟/日期按画面高度的比例排版（`clockui::kClockHeightFrac`），随分辨率缩放。

## 已实现的协议面

`ShittimWallpaperXPCProtocol` 的 21 个 selector 全部实现（本扩展只对 `acquire` /
`update` / `invalidate` / `selectedChoicesDidChange` 有实际动作，其余按系统期望回
“无事可做”）。参数/回复的类白名单与 WallpaperMachine 一致，来源是其 MIT 许可的桥接头
（引用 kageroumado/phosphene）。

## 与 WallpaperMachine 的取舍

本扩展只做一件事：在锁屏画一个 Spine 场景。它不接管桌面墙纸、不播放视频、不做
下载/商店/设置面板。桌面墙纸保持系统原样（脚本只改 `Idle` 一侧）。

## 许可

- 本目录新代码：MIT（沿用本项目）。
- Spine Runtimes：Esoteric Software 许可，见 `macos/third_party/spine-cpp/LICENSE`。
- 私有 ABI 的协议声明参考 kageroumado/phosphene（MIT）。
- 资产版权归各自权利人，不随代码分发。
