# 剪影 Windows 版 · 源码说明

剪影 Windows 版的完整源码，使用 **Electron 45 + 原生 HTML / CSS / JavaScript** 编写，不依赖前端框架和打包器；OCR 使用离线 `tesseract.js`。界面与功能对应 macOS 版「剪影 3.2.0」。

## 目录结构

```
源码/
├── package.json               依赖、脚本与 electron-builder 配置
├── package-lock.json          锁定依赖版本
├── build.sh                   一键测试并构建 Windows 安装包
├── assets/
│   ├── icon.png / icon-512.png / tray-icon.png   由 macOS 版图标提取
│   ├── icon.ico               Windows 图标（make-icon.js 生成）
│   └── tessdata/              离线 OCR 模型（chi_sim / eng，tessdata_fast）
├── scripts/
│   ├── make-icon.js           PNG → 多尺寸 ICO
│   ├── afterPack.js           交叉打包时写入 exe 图标与版本信息（resedit）
│   └── test-algo.js           长截屏拼接算法自测（Node，无需 Electron）
└── src/
    ├── main/                  主进程
    │   ├── main.js            生命周期、托盘、全局热键、IPC、首选项/自定义尺寸窗口
    │   ├── snip.js            截图会话：多屏覆盖层、区域/活动窗口/延时截屏、提交动作
    │   ├── capture.js         desktopCapturer 抓屏、区域裁剪、活动窗口枚举调用
    │   ├── long.js            长截屏：边框/拉伸手柄/HUD、定时抓帧、预览与收尾
    │   ├── stitch.js          长截屏拼接引擎（位移匹配、吸顶吸底、追加/回滚）
    │   ├── pins.js            贴图窗口管理：拖动缩放、菜单、复制、另存、透明度
    │   ├── ocr.js             OCR 引擎与结果窗口（tesseract.js，离线）
    │   ├── store.js           偏好设置 JSON、历史目录、时间戳
    │   └── win-active.ps1     PowerShell + Win32：获取最上层可见窗口矩形
    ├── preload/preload.js     受限 IPC 桥（contextIsolation）
    └── renderer/
        ├── common/render.js   标注渲染核心（预览与导出共用同一套绘制逻辑）
        ├── common/icons.js    内置 SVG 图标
        ├── snip/              截图覆盖层：选区、放大镜、工具栏、样式弹层、文字输入
        ├── pin/               贴图窗口（图片 / 文字卡片、变换、缩放、透明度）
        ├── prefs/             首选项（通用 / 截屏 / 贴图 / 使用说明 / 关于）
        ├── customsize/        自定义尺寸截屏对话框
        ├── long/              长截屏拉伸手柄与 HUD 预览面板
        └── ocr/               文字识别结果窗口
```

## 环境要求

- Node.js 20+（开发时使用 22.x / 24.x）
- Windows 10 / 11 x64 用于运行；**也可以在 macOS / Linux 上交叉构建 Windows 安装包**（无需 Wine / Rosetta）
- 首次安装依赖需要访问 npm 源与 GitHub Releases（或使用镜像，见下）

## 开发与运行

```bash
cd 源码
npm install          # 或 npm ci
npm test             # 长截屏拼接算法自测（纯 Node）
npm start            # 开发模式启动（常驻托盘；可加 -- --snip 启动后立即截屏）
```

> 在 macOS 上开发调试时，若终端设置了 `ELECTRON_RUN_AS_NODE=1`，请先 `unset ELECTRON_RUN_AS_NODE` 再执行 `npm start`；无桌面会话的环境可能需要 `--no-sandbox --disable-gpu`。

## 构建 Windows 安装包

```bash
cd 源码
bash build.sh        # 等价于 npm test && npm run dist
```

产物输出到 `../安装包/剪影-3.2.0-Windows-Setup.exe`（NSIS 安装包，x64，约 133 MB）。安装包为未签名版本；如企业分发需要签名，可在 `package.json` 的 `build.win` 中配置证书，或对产物使用 `signtool` 签名。

构建细节：

1. `scripts/make-icon.js` 由 `assets/icon.png` 生成多尺寸 `assets/icon.ico`。
2. `electron-builder` 打包 `win-unpacked`；`build.win.signAndEditExecutable = false` 跳过需要 Wine 的 rcedit，改由 `scripts/afterPack.js` 用纯 JS 的 `resedit` 给 `剪影.exe` 写入图标与版本信息（ProductName / FileDescription / FileVersion 等）。
3. `build.toolsets.nsis = "1.2.1"` 使用 electron-builder 的新版 NSIS 工具集（内置 Apple Silicon 原生 `makensis`），因此在 Apple Silicon Mac 上也能直接生成 NSIS 安装包。
4. `node_modules` 与 `assets` 全部列入 `asarUnpack`：OCR 的 worker 脚本、wasm 核心、模型文件和运行时图标都在 `resources/app.asar.unpacked` 中，确保中文安装路径下 worker 线程也能正确解析依赖。
5. 在受限环境（如自带 `safe-delete` shim 的沙箱终端）中构建时，若 electron-builder 清理 `.tmp.lock` 报 `EISDIR`，可在命令前加 `CODEBUDDY_SAFE_DELETE_ENABLED=0`；普通本机终端无需设置。

网络较慢时可使用镜像：

```bash
ELECTRON_MIRROR=https://npmmirror.com/mirrors/electron/ \
ELECTRON_BUILDER_BINARIES_MIRROR=https://npmmirror.com/mirrors/electron-builder-binaries/ \
npm run dist
```

## 实现要点

### 1. 坐标系统：一切以截图原始像素为准

- 每个显示器覆盖层窗口大小为 `display.size`（DIP），`<canvas>` 的 CSS 尺寸铺满窗口，但 backing store 等于截图的**物理像素**尺寸（`display.size × scaleFactor`）。
- 所有选区、图形几何都保存在截图原始像素坐标系中；`unit = 原图像素 / DIP` 只用于把线宽、字号、手柄、放大镜等“视觉尺寸”换算成原图像素。
- 预览与导出共用 `renderShapes()`：预览直接绘制在 `canvas` 上，导出时新建与选区等大的离屏 canvas、平移 `-crop.x/-crop.y` 后调用同一个渲染函数。因此 100% / 125% / 150% 缩放下屏幕所见即导出所得。

### 2. 标注与特效

- 支持选择、矩形、圆角矩形、椭圆、箭头（经典/渐细/粗）、双箭头、直线、折线、画笔、荧光笔、马赛克、模糊、文字、序号、放大镜、橡皮擦。
- 马赛克：先按块大小降采样整图，再以 `imageSmoothingEnabled = false` 放大，按形状矩形裁剪；结果按原图缓存（`WeakMap<baseCanvas, Map<key, layer>>`）。
- 模糊：先把原图四周用边缘像素向外延展 `2×radius+4` 像素再整体高斯模糊并裁回，避免贴近截图边缘的模糊区域发暗/变透明；同样缓存整层。
- 放大镜：`drawImage` 从原图取源区域，以 `imageSmoothingEnabled = false` 放大到圆形裁剪区，带彩色圆环与白色十字。

### 3. 长截屏算法（`src/main/stitch.js`）

从 macOS 版 `LongStitcher` 移植并增强：

- **位移匹配**：9 个内容锚点，16 列灰度粗扫候选 + 160 列精确评分 + 行误差截尾平均；多条带投票聚类，选出候选位移列表。
- **候选验证**：对每个候选位移做重叠区行带校验（`evaluateAppend`）与尾部重复检测，逐像素精确对齐；周期重复内容（如等距列表）下自动跳过错误周期位移。
- **吸顶 / 吸底**：首次有效滚动时按行稳定性识别固定顶栏/底栏高度，之后新内容只追加到底栏之前，顶栏不重复拼接。
- **回滚与重复帧**：负位移只更新滚动位置，不重复追加；完全静止的帧直接跳过。
- **安全上限**：单张长图 28000 像素，超出后停止追加。
- 自测（`npm test`）覆盖 17 帧带吸顶/吸底与周期文本的合成滚动、向上回滚、逐像素比对，以及无吸顶场景 10 帧位移精确命中。

### 4. 主进程窗口

- 截图覆盖层：每个显示器一个 `frame:false`、`alwaysOnTop`（`screen-saver` 级别）窗口，铺满 `display.bounds`；选中区域进入编辑后关闭其余屏幕的覆盖层。
- 白板 / 透明白板：白板为白色画布；透明白板窗口 `transparent:true`，画布内选区以外用半透明黑遮罩，选区内透明露出真实桌面，导出为透明背景 PNG + 标注。
- 长截屏：4 条 2px 蓝色边框窗口 + 上下拉伸手柄窗口 + HUD 预览窗口；全部开启 `setContentProtection(true)`，避免被自己的抓帧拍进去；抓帧用 `desktopCapturer.getSources({types:['screen']})` 取对应显示器缩略图并按选区裁剪。
- 贴图：无边框透明置顶窗口，渲染层用 `canvas` 维护图像/文字卡片，拖动、缩放、旋转、翻转、灰度都直接作用于 `canvas`，复制/另存时输出当前 `canvas.toDataURL('image/png')`。
- 活动窗口：`win-active.ps1` 内嵌 C# P/Invoke（`SetProcessDpiAwarenessContext(-4)` + `EnumWindows` + `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`），输出物理像素矩形，再由 `screen.screenToDipPoint()` 转为 DIP。
- 安全：`contextIsolation: true`、`nodeIntegration: false`、preload 白名单 IPC 通道、页面 CSP、禁止新窗口与页面跳转。

### 5. 数据与路径

- 偏好：`%APPDATA%\剪影\prefs.json`（macOS 开发时为 `~/Library/Application Support/剪影/prefs.json`）。
- 历史截图：`%USERPROFILE%\.剪影\history`（与 macOS 版一致）。
- 偏好键：`loupe`、`history`、`mosaicBlock`、`blurRadius`、`pinShadow`，以及 `lastRegionX/Y/W/H`。

## 已知差异与限制

- 安装包未签名，Windows SmartScreen 会提示未知发布者。
- 未实现 macOS 版的 `⌘ + 拖拽` 超级截屏与悬停窗口高亮；Windows 版对应能力为 F1 / 托盘「活动窗口截屏」/ 手动框选。
- 长截屏采用约 220ms 轮询抓帧，而非滚轮事件驱动；快速拖动滚动条跳过整屏内容时可能无法拼接。
- 单张长图最高 28000 像素（受 Chromium canvas 尺寸限制）。
- 长截屏 HUD 在选区几乎占满整个屏幕时可能落在选区内侧，依赖 Windows 10 2004+ 的 `WDA_EXCLUDEFROMCAPTURE` 内容保护避免被拍入；更老的 Windows 10 版本建议不要把选区拉到全屏。
- 活动窗口枚举在混合 DPI 多屏下优先使用 Per-Monitor V2；极老版本 Windows 会退回系统 DPI 感知，可能出现位置偏移。
- OCR 使用 Tesseract 离线模型，对极小字号、复杂排版或手写体准确率有限；清晰印刷体效果最好。

## 自测清单

已完成的验证：

- `npm test`：长截屏算法 2 组测试全部通过（含吸顶/吸底、周期文本、向上回滚、逐像素一致）。
- 在 Electron 45 中离屏加载各渲染页面并截图检查布局：首选项 5 页（通用 / 截屏 / 贴图 / 使用说明 / 关于）、自定义尺寸、贴图文字卡片、长截屏 HUD、OCR 结果、截图选区/编辑/白板/长图编辑界面。
- 端到端脚本驱动截图覆盖层：框选 → 拖手柄改选区 → 绘制矩形/椭圆/箭头/双箭头/画笔/荧光笔/马赛克/模糊/序号/放大镜/文字 → 修改样式与粗细 → 撤销重做 → 拖动与双击编辑文字 → 导出 PNG 并检查像素结果；自动长截屏、透明白板导出、长图编辑保存、OCR 调用均验证通过。
- 真实 `OcrManager` 端到端：离线中英文模型识别测试图得到正确文字并自动写入剪贴板，结果窗口渲染正常。
- 打包验证：`剪影-3.2.0-Windows-Setup.exe`（NSIS，133 MB）构建成功；`剪影.exe` 图标组 4 个尺寸、版本信息（ProductName / FileVersion 3.2.0）已写入；`app.asar.unpacked` 路径下 OCR worker 可独立运行并正确识别测试图。

未能在当前 macOS 环境中实机验证的部分：Windows 上的真实桌面抓屏、托盘交互、全局热键 F1/F3、活动窗口枚举与长截屏实际滚动。相关代码均按 Electron / Win32 文档实现，首次在 Windows 上运行时建议按「使用说明」逐项确认。
