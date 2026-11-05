# Windows config.exe 静态分析

分析对象为 `macos/reference/windows/arm64/config.exe`，另保留 x64 版本。它是原生 C++ Windows GUI 程序，不是 .NET 程序（CLR 目录为零）。导入表包含 Win32、Direct2D、DirectWrite、Direct3D 11 和 DirectComposition 接口。分析过程中没有运行 Windows 可执行文件。

已使用 Ghidra 12.2 对 ARM64 程序进行高层反编译，导出 113 个与设置界面、配置解析和页面调用相关的函数。结果保存在 `decompiled/`，包含字符串引用表、调用关系和文件校验清单。它们是推断类型与变量名的伪 C，不是原作者源码，也不能直接重新编译为原程序。少数底层函数含未识别指令警告；导航表和本文引用的页面构建调用均有实际输出证据。下面的简化伪代码由人工整理。

ARM64 文件 SHA-256：`947bf41fef546e048d972d56d4cd99812980bd61744433f128e959e35e215246`。

## 已保存的证据

- `embedded-config-fragments.txt`：48 段内嵌配置说明，带虚拟地址。
- `embedded-defaults.json`：56 处字面量赋值片段。部分值为空是因为程序在运行时拼接后续值，不能据此认定默认值为空，也不能把它当作完整配置文件。
- `strings-utf8.json`：筛选后的 UTF-8 字符串及地址。
- `strings-utf16.json`：设置界面文字所在地址区间的 UTF-16 字符串。
- `decompiled/`：113 个 Ghidra 函数、`ui-references.tsv`、`layout-callers.tsv`、`functions.tsv` 和校验清单。
- `config-arm64.asm.gz`：LLVM objdump 生成的完整反汇编，解压后可按地址查找。
- `pe-imports.txt`：PE 头和导入表。
- `metadata.json`：架构、节区、校验值与提取统计。

配置说明覆盖昼夜自动切换、场景、语音、背景音乐、字幕、摸头、帧率和锁屏行为。配置中的 Windows 路径和系统集成方式不能直接用于 macOS。

## 已核对的解析逻辑

`voice_volume` 分支位于 `0x140082ef4` 至 `0x140082f88`。完整解析十进制整数，失败时保留当前值，成功时限制在 0 到 100。普通可表示整数输入的等价伪代码：

```cpp
if (parse_entire_decimal(value, &parsed)) {
    settings.voice_volume = clamp(parsed, 0, 100);
    return true;
}
return false;
```

`frame_rate_limit` 分支位于 `0x140083398` 至 `0x140083438`。成功解析时先限制在 0 到 480，正数至少为 24；0 表示不限帧。失败时保留旧值，再进行同样的最小正数规范化：

```cpp
bool valid = parse_entire_decimal(value, &parsed);
int fps = valid ? clamp(parsed, 0, 480) : settings.frame_rate_limit;
settings.frame_rate_limit = fps > 0 ? max(24, fps) : 0;
return valid;
```

以上没有对超出整数范围的文本输入作等价性保证。`follow_time_of_day`、`night_start` 和 `night_end` 的字符串和调用位置已定位，时间解析函数尚未完整还原。

## 重新提取

在仓库根目录运行：

```sh
python3 macos/lockscreen/tools/extract-config-reference.py \
  macos/reference/windows/arm64/config.exe \
  macos/lockscreen/docs/windows-config
```

该脚本仅提取 PE 中的文本证据，不生成反编译源码。汇编文件和导入表需另用支持 ARM64 PE 的 `objdump` 生成。

## 页面布局与 macOS 重写

`decompiled/1400694f8.c` 给出主导航顺序和 ID；`140031ca0.c` 创建九个页面容器，`1400593f0.c` 负责切换页面并把详情页归到对应主栏目。

| ID | 原版页面 | 主要证据函数 | macOS 实现 |
| --- | --- | --- | --- |
| 0 | 场景 | `1400388e8` | 24 小时时段条、时段列表、添加时段；保留固定场景模式 |
| 1 | 时段编辑 | `140037068` | 名称、开始/结束时间、九个场景缩略图、时段音乐 |
| 2 | 声音 | `14003acb0`、`14003d910` | 语音、BGM、字幕分组、音量、音乐导入、系统声音入口 |
| 3 | 字幕外观 | `14003bd10` | 字幕预览、底色、文字/边框颜色、透明度、边框、圆角、字号 |
| 4 | 显示与登录 | `140039c20` | 帧率上限、密码画面说明、显示器、系统时钟入口、屏保开关 |
| 5 | 系统 | `14003c928` | 启用、登录启动、配置目录、恢复、诊断和高级页面入口 |
| 6 | 高级设置 | `140033af8` | macOS 登录方式说明、系统设置和配置入口 |
| 7 | 疑难解答 | `140036220` | 当前状态、重新检查、导出应用日志与配置 |
| 8 | 关于 | `140032938` | fork 来源、项目说明、版权和许可证入口 |

macOS 窗口使用 AppKit 原生控件和系统外观；还原的是页面层级、分组及操作流程，未声称逐像素复制 Windows 自绘控件。Windows Hello、凭据提供程序、注册表、跳过 Windows 锁屏等专属项目由 macOS 系统说明和对应设置入口替代。当前音频导入支持 MP3，每时段一首自选曲；字幕使用附带字体，尚未移植 Windows 的语音包、曲库多选随机播放和自定义字体导入。这些属于平台功能差异，不能把它们当作已实现的 Windows 功能。

`macos/lockscreen/src/MenuBarMain.swift` 为界面入口；`LockScreenPreferences.swift` 保存时段和外观，扩展读取同一配置。旧版昼夜时间和场景候选无需手动迁移，首次编辑时段后才写入新的时段列表。拆分最长时段时复制其场景和音乐设置，移除时段后其时间自然并入前一个时段；至少保留一个启用的场景。

Ghidra 脚本位于 `macos/lockscreen/tools/ghidra/`。安装官方 Ghidra 12.2 后，在仓库根目录运行（`GHIDRA_HOME` 指向安装目录；macOS 需要可用的本机反编译后端）：

```sh
mkdir -p /tmp/shittim-config-project
"$GHIDRA_HOME/support/analyzeHeadless" /tmp/shittim-config-project Config \
  -import macos/reference/windows/arm64/config.exe \
  -scriptPath macos/lockscreen/tools/ghidra \
  -postScript ExportConfig.java /tmp/shittim-config-decompiled
"$GHIDRA_HOME/support/analyzeHeadless" /tmp/shittim-config-project Config \
  -process config.exe -noanalysis \
  -scriptPath macos/lockscreen/tools/ghidra \
  -postScript ExportLayout.java /tmp/shittim-config-decompiled
```

运行 `python3 macos/lockscreen/tools/check-settings-ui.py --output macos/lockscreen/build/verification/settings`，会使用隔离配置验证 ⌘,、页面路由、设置保存、时段添加/移除、候选场景保留、字幕依赖，并输出九页在两种外观、两种宽度下的渲染图和长页面底部图。它不会启动真实锁屏、修改用户配置或注册登录启动。
