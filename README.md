# 剪影

本地截图、标注、贴图与长截屏工具，包含 **macOS 版** 与 **Windows 版**。所有截图与历史记录只保存在本机，不联网、不上传；界面与操作参照 Snipaste，长截屏、白板与透明白板为本项目附加功能。

当前版本：**macOS 3.2.0** · **Windows 3.3.0（原生版）**

---

## 下载安装

| 平台 | 版本 / 体积 | 仓库内文件 | Release 下载 |
| --- | --- | --- | --- |
| macOS 12+ | 3.2.0 · 约 0.2 MB | [`macOS/剪影.pkg`](macOS/剪影.pkg) | [Jianying-3.2.0-macOS.pkg](https://github.com/hny2235703602-sys/jianying/releases/download/v3.3.0/Jianying-3.2.0-macOS.pkg) |
| Windows 10/11 x64 | 3.3.0 原生版 · 约 0.5 MB | [`Windows/剪影-3.3.0-Windows-Setup.exe`](Windows/剪影-3.3.0-Windows-Setup.exe) | [Jianying-3.3.0-Windows-Setup.exe](https://github.com/hny2235703602-sys/jianying/releases/download/v3.3.0/Jianying-3.3.0-Windows-Setup.exe) |

- **Windows 3.3.0 原生版**：C++17 + Win32 + GDI+ 单文件程序，不依赖 Electron / Chromium / .NET / 任何运行时。安装包 **526,533 字节（约 0.5 MB）**，程序本体 **745,984 字节（约 0.73 MB）**。相比旧 Electron 版安装包 139,207,622 字节（约 133 MB），体积约为 **1/264**；相比旧版 413 MB 解压目录，约为 **1/560**。冷启动、截屏与标注不再经过 Chromium，延迟从秒级降到几十毫秒级。
- 旧版 Electron 安装包仍保留在 [Release v3.2.0](https://github.com/hny2235703602-sys/jianying/releases/tag/v3.2.0)（约 133 MB，内置 Tesseract 离线 OCR 模型），仅在系统缺少 Windows OCR 语言包等特殊情况下作为备选。
- Release 下载资源使用英文文件名，与仓库内文件内容一致。校验值见 [`SHA256SUMS.txt`](SHA256SUMS.txt)。

> 两个安装包均未做商业代码签名：macOS 首次打开若被 Gatekeeper 拦截，请右键「打开」或在「系统设置 → 隐私与安全性」中放行；Windows 若出现 SmartScreen 提示，点击「更多信息 → 仍要运行」。

---

## 功能一览

- **截屏**：F1 截屏、重复上一次区域、活动窗口截屏、延时 3 秒、自定义尺寸、白板、透明白板、长截屏。
- **选区**：拖拽框选、8 个手柄调整、像素放大镜（取色并复制颜色值）、Shift 正方形、Alt/Option 中心扩展。
- **标注**：选择、矩形、圆角矩形、椭圆、箭头、双箭头、直线、折线、画笔、荧光笔、马赛克、模糊、文字、序号、放大镜、橡皮擦；7 种颜色、5 档粗细、箭头样式（经典/渐细/粗）、实线/虚线/点线、80 步撤销重做。
- **导出**：复制到剪贴板、保存 PNG、贴到屏幕、自动保存历史记录（`~/.剪影/history`）。
- **贴图**：悬浮置顶、拖动、缩放、旋转、翻转、灰度、透明度、复制、另存为 PNG、剪贴板文字生成文字卡片。
- **长截屏**：框选后滚动页面自动拼接，自动识别吸顶/吸底，支持向上回滚与重复帧过滤，完成后进入同一套标注界面。
- **文字识别（OCR）**：macOS 使用系统 Vision；Windows 原生版使用系统内置 `Windows.Media.Ocr`（不随包携带模型，安装包保持约 0.5 MB），识别结果自动复制到剪贴板。
- **首选项**：通用、截屏、贴图、**使用说明**、关于；两个版本都内置了文字版使用说明，忘记快捷键时可随时查看。

各平台详细操作：

- macOS：启动后左键点击菜单栏剪刀图标截屏，右键打开菜单；首选项 →「使用说明」标签。
- Windows：[`Windows/使用说明.md`](Windows/使用说明.md)，或首选项 →「使用说明」标签。

---

## 仓库结构

```
.
├── README.md
├── SHA256SUMS.txt
├── macOS/
│   ├── README.md              # macOS 构建与签名说明
│   ├── 剪影.pkg                # macOS 安装包（3.2.0，约 0.2 MB）
│   └── 源码/                  # Swift + Cocoa 源码
│       ├── build.sh
│       ├── Info.plist
│       ├── main.swift         # 菜单栏、全局热键、超级截屏事件监听
│       ├── part1.swift        # 屏幕捕获、工具/图形模型、偏好与日志
│       ├── part2.swift        # 选区、工具栏、标注绘制、放大镜、导出、OCR
│       ├── part3.swift        # 贴图窗口
│       ├── part4.swift        # 截屏会话、活动窗口、白板、贴图调度
│       ├── part6.swift        # 长截屏拼接算法与界面
│       ├── prefs.swift        # 首选项（含使用说明）
│       └── snipaste.icns
└── Windows/
    ├── 使用说明.md
    ├── 剪影-3.3.0-Windows-Setup.exe   # 原生版 NSIS 安装包（约 0.5 MB）
    └── 源码/                  # C++17 Win32 + GDI+ 原生源码
        ├── README.md          # 架构、构建与测试说明
        ├── build.sh           # 交叉编译 + 算法自测 + NSIS 打包
        ├── src/               # main / gfx / snip / pins / long / stitch / ocr / ui
        ├── res/               # 图标、清单、版本信息
        ├── scripts/           # 长截屏拼接算法自测
        └── installer/         # NSIS 安装脚本
```

---

## 从源码构建

### macOS

```bash
cd macOS/源码
bash build.sh
```

需要 macOS 12+、Xcode 命令行工具（`swiftc`），以及钥匙串中的代码签名证书 `Jianying Local Signer`（固定签名可保留屏幕录制与辅助功能授权）。`build.sh` 会编译并安装到 `/Applications/剪影.app`。重新生成安装包：

```bash
rm -rf /tmp/jy-pkg-root && mkdir -p /tmp/jy-pkg-root
ditto /Applications/剪影.app /tmp/jy-pkg-root/剪影.app
pkgbuild --root /tmp/jy-pkg-root --install-location /Applications \
  --identifier com.local.jianying --version 3.2.0 ../剪影.pkg
```

详见 [`macOS/README.md`](macOS/README.md)。

### Windows（原生版）

```bash
cd Windows/源码
bash build.sh        # 交叉编译 + 算法自测 + 生成 NSIS 安装包
```

依赖：llvm-mingw（`x86_64-w64-mingw32-clang++` / `windres`）或 MSYS2 / MinGW-w64（`x86_64-w64-mingw32-g++`），以及 NSIS 3.x（`makensis`）。可在 Windows 的 MSYS2 里直接构建，也可在 macOS / Linux 上交叉构建。链接的系统库只有 Windows 自带的 `gdiplus / gdi32 / user32 / shell32 / comctl32 / comdlg32 / ole32 / shlwapi / dwmapi / msimg32` 等。详见 [`Windows/源码/README.md`](Windows/源码/README.md)。

---

## 版本说明

### Windows 3.3.0（原生重构）

- 用 C++17 + Win32 + GDI+ 完整重写，移除 Electron 45 / Chromium / Node 运行时：安装包 133 MB → **0.53 MB（约 1/264）**，程序本体 **0.73 MB** 单文件。
- 功能保留：托盘菜单、F1/F3 全局热键、16 种标注工具与样式/粗细/撤销重做、放大镜取色、文字输入法、贴图（拖动/缩放/旋转/翻转/灰度/透明度/菜单）、白板与透明白板、长截屏（含吸顶吸底、回滚、HUD、28000px 上限）、离线 OCR（改用 Windows 内置 OCR）、首选项 5 页含使用说明、历史记录与上次区域。
- 长截屏算法从 Swift/JS 移植到 C++ 并加入候选位移校验，`scripts/test_stitch.cpp` 逐像素自测通过。
- 已在 Wine 8 + Xvfb + openbox 下完成界面与交互回归（选区、标注、文字、导出 PNG、透明导出、长截屏、贴图、自定义尺寸、首选项、F1/Esc 热键）；真实 Windows 实机上的桌面抓屏、托盘、系统 OCR 仍需确认。

### macOS 3.2.0

- 长截屏算法优化（精确逐行吸顶/吸底检测、9 锚点投票 + 截尾平均、候选验证、滚轮累计量复位等）；窗口改为底图 + 标注两层降低重绘开销；`build.sh` 开启全模块优化与死代码裁剪；修复超级截屏误触发、⌘+单击补发、多屏编辑焦点等问题。
- 两个版本首选项均新增「使用说明」标签（纯文字、体积可忽略）。

## 已知差异

- macOS 版支持 `⌘ + 拖拽` 超级截屏与悬停窗口高亮；Windows 版未绑定该手势，可用 F1、托盘「活动窗口截屏」或手动框选。
- Windows 原生版 OCR 依赖 Windows 自带 OCR 语言包（中文 Windows 默认带 zh-Hans）；精简系统缺少语言包时会提示失败，此时可安装系统「光学字符识别」功能或改用 Release v3.2.0 的 Electron 版（内置 Tesseract 模型）。
- Windows 原生版长截屏以约 220ms 轮询抓帧并自动比对位移，macOS 版由滚轮事件驱动；单张长图上限 28000 像素。
- Windows 原生版在 macOS 上交叉编译并通过 Wine 测试，真实 Windows 环境下的桌面抓屏、托盘、全局热键与系统 OCR 建议实机确认后再广泛分发。
