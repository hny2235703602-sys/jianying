# 剪影 macOS 版

版本 3.2.0 · Swift + Cocoa 原生应用 · 适用于 macOS 12 及以上

## 安装与使用

1. 双击 `剪影.pkg`，按向导安装到 `/Applications/剪影.app`。
2. 首次启动后应用常驻**菜单栏**（剪刀图标），不显示 Dock 图标。
3. 左键点击菜单栏图标开始截屏；右键打开完整菜单：

   - 截屏（F1 / fn + F1）、重复上一次区域、活动窗口截屏、延时 3 秒截屏、自定义尺寸截屏…、长截屏、白板模式、透明白板
   - 贴图（剪贴板，F3）、最近一次截图贴图、显示/隐藏全部贴图、截图历史目录
   - 首选项…、关于剪影、退出

4. 更多操作说明可在应用内「首选项 → 使用说明」查看，包括：
   - 选区：拖拽框选；按住 `⌘ Command` 拖拽为超级截屏（单击不拖动不会触发）；
   - 选区按键：`C` 复制放大镜颜色、`Shift` 切换 RGB/HEX、`Esc` 取消；
   - 标注按键：`⌘Z` 撤销、`⇧⌘Z` 重做、数字 `1–5` 调粗细、`Delete` 删除选中图形；
   - 完成：`Enter` / `⌘C` 复制并关闭、`⌘S` 保存 PNG、`⌘T` 贴图、`⌘W` / `Esc` 取消；
   - 贴图：拖动移动、拖边缘缩放、双击或 `Esc` 关闭、`Option + 滚轮` 调透明度、`⌘ + 滚轮` 缩放、右键菜单可复制/另存/旋转/翻转/灰度。

首次截屏时系统会请求「屏幕录制」与「辅助功能」权限，授权后需要重启一次应用。

## 源码结构

| 文件 | 说明 |
| --- | --- |
| `main.swift` | 应用入口、菜单栏状态项、托盘菜单、全局快捷键、`⌘ + 拖拽` 超级截屏事件监听 |
| `part1.swift` | 屏幕捕获、窗口列表与辅助功能元素链、工具/图形模型、颜色板、偏好设置封装、日志 |
| `part2.swift` | 选区与标注编辑器：工具栏、样式弹层、16 种标注工具、放大镜、文字输入、撤销重做、导出、OCR、启动长截屏 |
| `part3.swift` | 贴图窗口：拖动、缩放、右键菜单、旋转/翻转/灰度、透明度/缩放滚轮、PinManager |
| `part4.swift` | 截屏会话 SnipSession：多屏覆盖层、区域/活动窗口/延时/自定义尺寸截屏、白板、贴图、OCR 面板 |
| `part6.swift` | 长截屏：像素工具、LongStitcher 拼接引擎、边框/拉伸手柄/HUD、LongCaptureController |
| `prefs.swift` | 首选项窗口：通用 / 截屏 / 贴图 / 使用说明 / 关于 |
| `Info.plist` | 应用元数据（版本 3.2.0，`LSUIElement=true`） |
| `build.sh` | 编译、签名并安装到 `/Applications/剪影.app` |
| `snipaste.icns` | 应用图标 |

## 构建

要求：macOS 12+、Xcode 命令行工具（`swiftc`、`codesign`、`pkgbuild`）。

```bash
cd 源码
bash build.sh
```

`build.sh` 做的事情：

1. 使用 `swiftc -swift-version 5 -O -whole-module-optimization -Xlinker -dead_strip` 编译全部 Swift 源文件，并用 `strip -x` 裁剪符号；
2. 组装 `/tmp/剪影-rebuild.app`，拷入 `Info.plist` 与图标；
3. 用钥匙串中的固定签名身份 **`Jianying Local Signer`** 对 app 签名并校验；
4. 安装到 `/Applications/剪影.app`（替换旧版本）。

> 必须使用固定签名身份：每次更换签名都会导致 macOS 的「屏幕录制」「辅助功能」授权失效。若你的 Mac 上没有该证书，可在「钥匙串访问 → 证书助理 → 创建证书」新建一个代码签名证书，并把 `build.sh` 里的 `Jianying Local Signer` 改成你的证书名称。
>
> 首次截屏需要「屏幕录制」权限，超级截屏与活动窗口/元素链需要「辅助功能」权限；授权后请退出并重新打开剪影。

### 重新生成 pkg

```bash
rm -rf /tmp/jy-pkg-root && mkdir -p /tmp/jy-pkg-root
ditto /Applications/剪影.app /tmp/jy-pkg-root/剪影.app
pkgbuild --root /tmp/jy-pkg-root --install-location /Applications \
  --identifier com.local.jianying --version 3.2.0 ../剪影.pkg
```

安装包未使用 Apple Developer ID 签名/公证，其他 Mac 首次打开可能被 Gatekeeper 拦截，可右键「打开」或在「系统设置 → 隐私与安全性」中放行。

## 数据位置

- 截图历史：`~/.剪影/history`
- 偏好设置：`~/Library/Preferences/com.local.jianying.plist`（UserDefaults domain `com.local.jianying`）
- 调试日志：`/tmp/jianying-debug.log`

所有数据只保存在本机，不联网、不上传；OCR 使用系统 Vision 框架离线识别。
