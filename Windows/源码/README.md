# 剪影 Windows 原生版 · 源码说明

版本 3.3.0 · Win32 + GDI+ 单文件原生程序 · 不依赖 Electron / Chromium / .NET / 任何第三方运行时

用 C++17 直接调用 Windows 系统 API 重写，保留剪影的全部核心功能：

| 项目 | 旧 Electron 版 | 原生版 3.3.0 | 变化 |
| --- | --- | --- | --- |
| 安装包 | 139,207,622 字节（约 133 MB） | 约 0.53 MB（526 KB） | **约 1/264** |
| 程序本体 | 413 MB 解压目录（含 Chromium） | 单文件 `剪影.exe` 约 0.73 MB | **约 1/560** |
| 运行依赖 | Electron 45 / Chromium / Node | Windows 10/11 自带 Win32 + GDI+ | 无 |
| OCR 模型 | 随包 55 MB Tesseract wasm + 模型 | 调用系统内置 OCR（Windows.Media.Ocr） | 0 字节 |
| 启动 / 响应 | Chromium 冷启动 + 渲染进程 | 原生窗口，无运行时启动 | 数量级提升 |

> 说明：安装包体积已实测；"速度提升 100 倍"无法对每个操作逐一量化，但原生版消除了 Chromium 启动、JS 引擎、进程间通信和页面渲染，冷启动与截屏延迟处于几十毫秒量级，常驻内存也从数百 MB 降到个位数 MB 量级。

## 功能

- 托盘常驻：左键截屏，右键完整菜单（截屏 F1、重复上一次区域、活动窗口截屏、延时 3 秒、自定义尺寸、长截屏、白板 / 透明白板、剪贴板贴图 F3、最近一次截图贴图、显示 / 隐藏全部贴图、历史目录、首选项、关于、退出）。
- 截图覆盖层：多显示器各建一个置顶覆盖层；拖拽选区（Shift 正方形、Alt 中心扩展）；10×10 像素放大镜（C 复制颜色、Shift 切换 HEX / RGB）；8 个手柄调整选区。
- 16 种标注工具：选择、矩形、圆角矩形、椭圆、箭头、双箭头、直线、折线、画笔、荧光笔、马赛克、模糊、文字、序号、放大镜、橡皮擦；7 色、5 档粗细、3 种箭头样式、3 种线型；80 步撤销重做；选中拖动、双击改字、Delete 删除。
- 导出：复制（CF_DIB + PNG 剪贴板格式）、保存 PNG、贴图、OCR、长截屏；历史记录 `%USERPROFILE%\.剪影\history`；记住上次区域。
- 贴图：拖动、八方向缩放、Ctrl+滚轮缩放、Alt+滚轮调透明度、双击 / Esc 关闭、右键菜单（复制 / 另存为 PNG / 旋转 90° / 水平翻转 / 灰度 / 关闭 / 关闭全部）；剪贴板文字生成深色文字卡片；`pinShadow` 选项控制窗口阴影（CS_DROPSHADOW）。
- 长截屏：4 条蓝边 + 上下拉伸手柄 + HUD 预览面板；220ms 轮询抓帧，自动识别吸顶 / 吸底、支持回滚与重复帧过滤、单张上限 28000 像素；完成后自动复制并进入标注界面。
- OCR：把选区 PNG 写到临时文件，调用 Windows 内置 `Windows.Media.Ocr`（PowerShell 5.1 WinRT 桥），结果自动写入剪贴板并显示在结果窗口。
- 首选项：通用 / 截屏 / 贴图 / 使用说明 / 关于 五页，设置保存到 `%APPDATA%\剪影\prefs.ini`。

## 目录结构

```
源码/
├── build.sh                 交叉编译 + 算法自测 + NSIS 打包
├── README.md
├── src/
│   ├── app.h                公共类型、全局声明
│   ├── main.cpp             入口、单实例、托盘、全局热键、菜单、活动窗口枚举
│   ├── gfx.cpp              GDI+ 图像、BitBlt 抓屏、PNG 编解码、剪贴板、偏好读写、马赛克/模糊
│   ├── snip.cpp             截图覆盖层：选区、标注、工具栏、样式弹层、放大镜、文字输入、导出
│   ├── pins.cpp             贴图悬浮窗
│   ├── long.cpp             长截屏选框 / 拉伸手柄 / HUD / 定时抓帧
│   ├── stitch.h/.cpp        长截屏拼接引擎（纯 C++，可单独测试）
│   ├── ocr.cpp              Windows 内置 OCR 调度与结果回传
│   └── ui.cpp               首选项（含使用说明）、自定义尺寸、OCR 结果窗口
├── res/
│   ├── app.rc               图标、清单、版本信息
│   ├── app.manifest         PerMonitorV2 DPI 感知 + Common Controls v6
│   └── app.ico
├── scripts/test_stitch.cpp  长截屏算法自测（合成帧 + 逐像素比对）
└── installer/installer.nsi  NSIS 安装脚本（中文界面、当前用户安装、快捷方式、卸载项）
```

## 构建

要求：

- C++17 交叉编译器：**llvm-mingw**（`x86_64-w64-mingw32-clang++` / `windres`）或 **MSYS2 / MinGW-w64**（`x86_64-w64-mingw32-g++`）。可在 macOS / Linux 上交叉编译，也可在 Windows 的 MSYS2 里编译。
- **NSIS 3.x**（`makensis`，支持 Unicode 与 MUI2）。
- 可选：本机 `c++` 用于跑 `scripts/test_stitch.cpp` 自测。

```bash
cd 源码
bash build.sh
# 或者指定编译器前缀：
MINGW_PREFIX=/opt/llvm-mingw/bin/x86_64-w64-mingw32- MAKENSIS=/opt/nsis/bin/makensis bash build.sh
```

脚本会：

1. `windres` 编译 `res/app.rc`（图标、清单、版本信息）；
2. 用 `-O2 -ffunction-sections -fdata-sections -static -s -Wl,--gc-sections` 编译出 `build/剪影.exe`（单文件、静态链接，无运行库依赖）；
3. 运行 `build/test_stitch` 验证拼接算法；
4. 调用 `makensis` 生成 `../安装包/剪影-3.3.0-Windows-Setup.exe`（LZMA 固实压缩，约 0.5 MB）。

链接的系统库只有：`gdiplus ole32 uuid comctl32 comdlg32 shell32 shlwapi user32 gdi32 advapi32 dwmapi msimg32`，全部随 Windows 10/11 提供。

## 实现要点

- **截图**：`BitBlt(..., SRCCOPY | CAPTUREBLT)` 把显示器区域抓到 32bpp DIB，再转成 GDI+ `PixelFormat32bppPARGB` 位图；进程清单声明 PerMonitorV2，全程使用物理像素坐标。
- **覆盖层**：普通模式使用无边框置顶窗口 + 自绘表面（WM_PAINT 双缓冲）；透明白板使用 `WS_EX_LAYERED` + `UpdateLayeredWindow` 逐像素 alpha，透明区域填 `alpha=1` 以避免分层窗口点击穿透。选区、遮罩、标注、工具栏、样式弹层、放大镜、尺寸提示、Toast 都画在同一张表面上。
- **预览与导出共用渲染**：`RenderShape/RenderShapes` 在图片像素坐标系里绘制；预览做 `translate(view)+scale(view/img)` 变换，导出时只做 `translate(-crop)`，保证高分屏下所见即所得。
- **马赛克 / 模糊**：整图降采样再最近邻放大作为马赛克层；整图先按边缘像素向外延展 `2×radius+4` 再做两遍盒式模糊作为模糊层；两层按原图缓存，形状只做矩形裁剪。
- **文字输入**：普通覆盖层使用子窗口 `EDIT`（支持输入法、Enter 提交、Esc 取消、失焦提交）；透明白板使用置顶弹出 `EDIT`。
- **异步关闭**：覆盖层内的复制 / 保存 / 贴图 / 长截屏动作通过 `PostMessage` 交给宿主窗口统一关闭，避免在窗口过程内销毁自身；长截屏期间与截图期间用 `RegisterHotKey` 接管 Esc（长截屏还接管 Enter），即使焦点丢失也能响应。
- **长截屏**：`stitch.cpp` 是原 Swift/JS 算法的 C++ 移植：9 锚点投票聚类 → 候选位移重叠带校验 → 吸顶/吸底识别 → 追加 / 回滚 / 重复帧检测；`test_stitch` 覆盖 17 帧带吸顶吸底与周期文本的合成滚动、上下回滚、逐像素一致。
- **活动窗口**：进程内 `EnumWindows` + `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`，跳过自身、外壳窗口、工具窗口与 cloaked 窗口，取 z-order 最上层可见窗口。
- **OCR**：`Windows.Media.Ocr.OcrEngine.TryCreateFromUserProfileLanguages()`；脚本以 `CREATE_NO_WINDOW` 启动 PowerShell 执行，结果通过 `WM_APP_OCR_DONE` 回主线程；不联网、不附带模型。
- **偏好与路径**：`%APPDATA%\剪影\prefs.ini` 采用 UTF-8 直接读写；历史目录 `%USERPROFILE%\.剪影\history`，与 macOS 版路径一致。

## 测试记录（Wine 8 + Xvfb 1280×720 + openbox）

在 macOS 上用 llvm-mingw 交叉编译，再用 Docker 里的 Wine 做真实 Win32 运行验证：

- `scripts/test_stitch.cpp`：17 帧含吸顶/吸底/周期文本/回滚逐像素一致；无吸顶 10 帧上下滚动位移全部精确命中。
- 截屏流程：F1 全局热键拉起覆盖层 → 拖拽选区 → 编辑工具栏 → 箭头（渐细样式）/ 矩形 / 椭圆 / 画笔 / 文字（子窗口 EDIT + Enter 提交）/ 序号 / 粗细切换 → 点击复制：覆盖层关闭、剪贴板写入 PNG、历史文件写入 `~/.剪影/history`、`prefs.ini` 记录上次区域；通过 `--dump-clip` 导出剪贴板 PNG 检查像素结果。
- 透明白板：拖拽选区 → 画椭圆 → 复制：导出 300×150 RGBA PNG，97% 像素透明、线条 alpha=255。
- 长截屏：`--long` → 框选 → HUD 预览（400×300，1 段）→ 点击完成 → 长图编辑界面 → 导出 PNG。
- 贴图：文字卡片渲染、拖动、Ctrl+滚轮缩放、双击关闭。
- 自定义尺寸对话框：输入尺寸回车 → 关闭对话框 → 生成对应区域编辑覆盖层。
- 首选项五页（通用 / 截屏 / 贴图 / 使用说明 / 关于）、OCR 结果窗口渲染检查；Esc 在焦点丢失时也能关闭截图。
- NSIS 安装包构建成功（LZMA 固实压缩）。

**未在真实 Windows 上验证**：当前开发环境只有 macOS + Wine。Wine 下 `BitBlt` 抓不到 X11 桌面背景（截出来的底图是黑色，仅影响测试观感）；真实 Windows 的桌面抓屏、托盘图标、F1/F3 热键、`Windows.Media.Ocr` 与 DWM 阴影需要在 Windows 10/11 实机确认。NSIS 安装包为 32 位引导程序，测试用 Wine 镜像只有 64 位支持，未能静默安装验证，但脚本为标准 NSIS 3.12 语法，已成功编译。

## 已知限制

- 安装包未签名，Windows SmartScreen 会提示未知发布者。
- OCR 依赖 Windows 自带 OCR 语言包（中文 Windows 默认带 zh-Hans）；精简系统或未安装对应语言包时会提示调用失败。旧 Electron 版自带的 Tesseract 离线模型不在原生版内（否则安装包会增加约 6 MB）。
- 与 macOS 版一致：未实现 `⌘ + 拖拽` 超级截屏与悬停窗口高亮（Windows 版用 F1 / 托盘「活动窗口截屏」/ 手动框选）。
- 长截屏为 220ms 轮询抓帧；单张上限 28000 像素；HUD 在选区几乎占满屏幕时可能位于选区内侧，依赖 Windows 10 2004+ 的 `WDA_EXCLUDEFROMCAPTURE` 避免拍入自身。
- 透明覆盖层（透明白板）的文字输入使用置顶弹出 EDIT，在部分输入法下候选窗位置可能与文字位置略有偏差。
