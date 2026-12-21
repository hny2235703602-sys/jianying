# 剪影

本地截图、标注、贴图与长截屏工具，包含 **macOS 版** 与 **Windows 版**。所有截图与历史记录只保存在本机，不联网、不上传；界面与操作参照 Snipaste，长截屏、白板与透明白板为本项目附加功能。

当前版本：**3.2.0**

---

## 下载安装

| 平台 | 安装包 | 说明 |
| --- | --- | --- |
| macOS 12+ | [`macOS/剪影.pkg`](macOS/剪影.pkg) · [Release 下载](https://github.com/hny2235703602-sys/jianying/releases/download/v3.2.0/Jianying-3.2.0-macOS.pkg) | 菜单栏常驻，Swift + Cocoa 原生应用，约 0.2 MB |
| Windows 10/11 x64 | [`Windows/剪影-3.2.0-Windows-Setup.exe`](Windows/剪影-3.2.0-Windows-Setup.exe) · [Release 下载](https://github.com/hny2235703602-sys/jianying/releases/download/v3.2.0/Jianying-3.2.0-Windows-Setup.exe) | 托盘常驻，Electron 应用，约 133 MB，内置离线 OCR 模型 |

> Release 中的下载资源使用英文文件名：`Jianying-3.2.0-macOS.pkg` 与 `Jianying-3.2.0-Windows-Setup.exe`，与仓库内文件内容一致。
>
> Windows 安装包约 133 MB，超过 GitHub 普通文件 100 MB 限制，仓库内通过 **Git LFS** 保存：直接点击上面的 Release 链接下载最方便；若 `git clone` 后需要使用安装包，请先安装 `git-lfs` 并执行 `git lfs pull`。
>
> 两个安装包均未做商业代码签名：macOS 首次打开若被 Gatekeeper 拦截，请右键「打开」或在「系统设置 → 隐私与安全性」中放行；Windows 若出现 SmartScreen 提示，点击「更多信息 → 仍要运行」。

校验值见 [`SHA256SUMS.txt`](SHA256SUMS.txt)。

---

## 功能一览

- **截屏**：F1 截屏、重复上一次区域、活动窗口截屏、延时 3 秒、自定义尺寸、白板、透明白板、长截屏。
- **选区**：拖拽框选、8 个手柄调整、像素放大镜（取色并复制颜色值）、Shift 正方形、Alt/Option 中心扩展。
- **标注**：选择、矩形、圆角矩形、椭圆、箭头、双箭头、直线、折线、画笔、荧光笔、马赛克、模糊、文字、序号、放大镜、橡皮擦；7 种颜色、5 档粗细、箭头样式（经典/渐细/粗）、实线/虚线/点线、80 步撤销重做。
- **导出**：复制到剪贴板、保存 PNG、贴到屏幕、自动保存历史记录（`~/.剪影/history`）。
- **贴图**：悬浮置顶、拖动、缩放、旋转、翻转、灰度、透明度、复制、另存为 PNG、剪贴板文字生成文字卡片。
- **长截屏**：框选后滚动页面自动拼接，自动识别吸顶/吸底，支持向上回滚与重复帧过滤，完成后进入同一套标注界面。
- **文字识别（OCR）**：Windows 版内置离线中英文模型，识别结果自动复制到剪贴板。
- **首选项**：通用、截屏、贴图、**使用说明**、关于；两个版本都内置了文字版使用说明，忘记快捷键时可随时查看。

各平台详细操作：

- macOS：启动后右键菜单栏剪刀图标打开菜单；首选项 →「使用说明」标签。
- Windows：[`Windows/使用说明.md`](Windows/使用说明.md)，或首选项 →「使用说明」标签。

---

## 仓库结构

```
.
├── README.md
├── SHA256SUMS.txt
├── macOS/
│   ├── README.md              # macOS 构建与签名说明
│   ├── 剪影.pkg                # macOS 安装包（3.2.0）
│   └── 源码/
│       ├── build.sh           # 编译、签名并安装到 /Applications/剪影.app
│       ├── Info.plist
│       ├── main.swift         # 托盘菜单、全局热键、超级截屏事件监听
│       ├── part1.swift        # 截图捕获、工具/图形模型、偏好与日志
│       ├── part2.swift        # 选区、工具栏、标注绘制、放大镜、导出、OCR
│       ├── part3.swift        # 贴图窗口
│       ├── part4.swift        # 截屏会话、活动窗口、白板、贴图调度
│       ├── part6.swift        # 长截屏拼接算法与界面
│       ├── prefs.swift        # 首选项窗口（含使用说明）
│       └── snipaste.icns
└── Windows/
    ├── 使用说明.md
    ├── 剪影-3.2.0-Windows-Setup.exe   # Git LFS
    └── 源码/
        ├── README.md          # Windows 版架构与构建说明
        ├── build.sh
        ├── package.json
        ├── assets/            # 图标与离线 OCR 模型（tessdata_fast）
        ├── scripts/           # 图标生成、afterPack、算法自测
        └── src/               # Electron 主进程 / preload / 渲染页面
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

### Windows

```bash
cd Windows/源码
npm install
npm test          # 长截屏拼接算法自测（纯 Node）
npm start         # 开发模式运行（Windows 上）
npm run dist      # 生成 NSIS 安装包到 ../安装包/
```

Windows 版使用 Electron 45 + 原生 HTML/CSS/JavaScript，无前端框架；`npm run dist` 可在 Windows 上构建，也可在 macOS / Linux 上交叉构建（`toolsets.nsis = "1.2.1"` 自带 Apple Silicon 原生 `makensis`，无需 Wine / Rosetta）。详见 [`Windows/源码/README.md`](Windows/源码/README.md)。

---

## 版本说明（3.2.0）

- macOS：`part6` 长截屏算法优化（精确逐行吸顶/吸底检测、9 锚点投票 + 截尾平均、候选验证、滚轮累计量复位等）；窗口改为底图 + 标注两层以降低重绘开销；`build.sh` 开启全模块优化与死代码裁剪；修复超级截屏误触发、⌘+单击补发、多屏编辑焦点等问题。
- Windows：全新 Electron 重写，实现 macOS 版的核心菜单、16 种标注工具、贴图、白板/透明白板、离线 OCR 与长截屏；长截屏算法从 Swift 移植并增加候选位移验证与 28000 像素上限。
- 两个版本首选项均新增「使用说明」标签（纯文字、体积可忽略）。

## 已知差异

- macOS 版支持 `⌘ + 拖拽` 超级截屏与悬停窗口高亮；Windows 版未绑定该手势，可用 F1、托盘「活动窗口截屏」或手动框选。
- Windows 版长截屏以约 220ms 轮询抓帧并自动比对位移，macOS 版由滚轮事件驱动；单张长图上限 28000 像素。
- Windows 版在 macOS 上交叉构建，真实 Windows 环境下的桌面抓屏、托盘与全局热键交互仍建议实机确认后再广泛分发。
