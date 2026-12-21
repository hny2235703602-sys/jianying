import Cocoa

/// 首选项窗口：风格参照 Snipaste 的几页式设置，只暴露本应用真正生效的选项。
final class PrefsWindowController: NSObject, NSWindowDelegate {
    static let shared = PrefsWindowController()
    private var win: NSWindow?

    func show() {
        if let w = win {
            NSApp.activate(ignoringOtherApps: true)
            w.makeKeyAndOrderFront(nil)
            return
        }
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 470, height: 380),
                         styleMask: [.titled, .closable], backing: .buffered, defer: false)
        w.title = "剪影 首选项"
        w.isReleasedWhenClosed = false
        w.delegate = self
        w.center()
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 470, height: 380))
        let tab = NSTabView(frame: NSRect(x: 12, y: 12, width: 446, height: 356))
        tab.addTabViewItem(tabItem("通用", buildGeneral()))
        tab.addTabViewItem(tabItem("截屏", buildSnip()))
        tab.addTabViewItem(tabItem("贴图", buildPin()))
        tab.addTabViewItem(tabItem("使用说明", buildGuide()))
        tab.addTabViewItem(tabItem("关于", buildAbout()))
        root.addSubview(tab)
        w.contentView = root
        win = w
        NSApp.activate(ignoringOtherApps: true)
        w.makeKeyAndOrderFront(nil)
    }

    func windowWillClose(_ notification: Notification) { win = nil }

    // MARK: - 构建工具

    private func tabItem(_ title: String, _ view: NSView) -> NSTabViewItem {
        let item = NSTabViewItem(identifier: title)
        item.label = title
        item.view = view
        return item
    }

    @discardableResult
    private func checkbox(_ v: NSView, _ title: String, key: String, y: CGFloat, x: CGFloat = 20, width: CGFloat = 390) -> NSButton {
        let b = NSButton(checkboxWithTitle: title, target: self, action: #selector(toggle(_:)))
        b.frame = NSRect(x: x, y: y, width: width, height: 22)
        b.state = Pref.flag(key) ? .on : .off
        b.identifier = NSUserInterfaceItemIdentifier(key)
        v.addSubview(b)
        return b
    }

    @discardableResult
    private func slider(_ v: NSView, key: String, def: Int, min minV: Double, max maxV: Double, y: CGFloat, x: CGFloat = 20) -> NSSlider {
        let s = NSSlider(value: Double(Pref.intOr(key, def)), minValue: minV, maxValue: maxV, target: self, action: #selector(sliderChanged(_:)))
        s.frame = NSRect(x: x, y: y, width: 400, height: 24)
        s.isContinuous = true
        s.allowsTickMarkValuesOnly = false
        s.numberOfTickMarks = Int(maxV - minV) + 1
        s.identifier = NSUserInterfaceItemIdentifier(key)
        v.addSubview(s)
        return s
    }

    @discardableResult
    private func label(_ v: NSView, _ text: String, y: CGFloat, x: CGFloat = 20, width: CGFloat = 400,
                       size: CGFloat = 12, bold: Bool = false, color: NSColor = .labelColor) -> NSTextField {
        let t = NSTextField(labelWithString: text)
        t.frame = NSRect(x: x, y: y, width: width, height: 20)
        t.font = NSFont.systemFont(ofSize: size, weight: bold ? .semibold : .regular)
        t.textColor = color
        t.lineBreakMode = .byWordWrapping
        t.maximumNumberOfLines = 0
        t.sizeToFit()
        t.frame = NSRect(x: x, y: y, width: width, height: max(18, t.frame.height))
        v.addSubview(t)
        return t
    }

    private func baseView() -> NSView {
        NSView(frame: NSRect(x: 0, y: 0, width: 416, height: 300))
    }

    // MARK: - 各页

    private func buildGeneral() -> NSView {
        let v = baseView()
        label(v, "全局热键", y: 252, size: 13, bold: true)
        label(v, "F1  截屏（Mac 上需按 fn + F1，或在系统设置中把 F1 用作标准功能键）", y: 226, color: .secondaryLabelColor)
        label(v, "F3  将剪贴板内容贴为悬浮图", y: 202, color: .secondaryLabelColor)
        checkbox(v, "启用超级截屏（按住 ⌘ Command，再用鼠标左键拖拽截图）", key: "superSnip", y: 158)
        checkbox(v, "截屏时显示像素放大镜（C 复制颜色值，Shift 切换 RGB/HEX）", key: "loupe", y: 128)
        checkbox(v, "截图后自动保存一份到历史目录（~/.剪影/history）", key: "history", y: 98)
        label(v, "修改立即生效；窗口关闭后设置会保留。", y: 40, color: .secondaryLabelColor)
        return v
    }

    private func buildSnip() -> NSView {
        let v = baseView()
        label(v, "马赛克块大小（像素）", y: 252, size: 13, bold: true)
        slider(v, key: "mosaicBlock", def: 8, min: 4, max: 24, y: 220)
        label(v, "模糊强度（半径像素）", y: 176, size: 13, bold: true)
        slider(v, key: "blurRadius", def: 10, min: 4, max: 24, y: 144)
        label(v, "马赛克和模糊都直接作用于截图原图，屏幕预览与导出结果一致。", y: 96, color: .secondaryLabelColor)
        label(v, "工具快捷键：⌘Z 撤销 · ⇧⌘Z 重做 · 1–5 切换线条粗细", y: 70, color: .secondaryLabelColor)
        return v
    }

    private func buildPin() -> NSView {
        let v = baseView()
        checkbox(v, "贴图窗口显示阴影", key: "pinShadow", y: 242)
        label(v, "双击贴图关闭，Esc 关闭；拖动边缘或四角可调整大小。\nOption + 滚轮调节透明度，Command + 滚轮缩放，Command + 拖动贴图。", y: 180, color: .secondaryLabelColor)
        label(v, "右键贴图可复制、另存为 PNG、旋转、翻转、灰度或关闭全部贴图。", y: 132, color: .secondaryLabelColor)
        return v
    }

    private func buildGuide() -> NSView {
        let v = baseView()
        let scroll = NSScrollView(frame: NSRect(x: 6, y: 6, width: 404, height: 288))
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.drawsBackground = false
        scroll.borderType = .noBorder
        let tv = NSTextView(frame: NSRect(x: 0, y: 0, width: 388, height: 288))
        tv.isEditable = false
        tv.isSelectable = true
        tv.drawsBackground = false
        tv.textContainerInset = NSSize(width: 6, height: 6)
        tv.minSize = NSSize(width: 0, height: 0)
        tv.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        tv.autoresizingMask = [.width]
        tv.isVerticallyResizable = true
        tv.isHorizontallyResizable = false
        tv.textContainer?.widthTracksTextView = true
        tv.textContainer?.containerSize = NSSize(width: 388, height: CGFloat.greatestFiniteMagnitude)
        let s = NSMutableAttributedString()
        let body: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 12), .foregroundColor: NSColor.labelColor]
        let head: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 12.5, weight: .semibold), .foregroundColor: NSColor.labelColor]
        let dim: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 11.5), .foregroundColor: NSColor.secondaryLabelColor]
        func add(_ t: String, _ a: [NSAttributedString.Key: Any], gap: CGFloat = 2) {
            let p = NSMutableParagraphStyle()
            p.lineSpacing = 2
            p.paragraphSpacing = gap
            var aa = a
            aa[.paragraphStyle] = p
            s.append(NSAttributedString(string: t + "\n", attributes: aa))
        }
        add("怎么截屏", head, gap: 3)
        add("• 按 F1（笔记本需 fn + F1）或点菜单栏剪刀图标；按住左键拖拽框选，松开进入标注。", body)
        add("• 按住 ⌘ Command 再拖拽 = 超级截屏；只单击不拖动则照常点击，不会触发截屏。", body)
        add("• 菜单栏右键还有：重复上一次区域、活动窗口截屏、延时 3 秒、自定义尺寸、长截屏、白板 / 透明白板。", body, gap: 8)
        add("截屏时的按键", head, gap: 3)
        add("• 选区阶段：C 复制放大镜颜色值，Shift 切换 RGB / HEX；Esc 取消。", body)
        add("• 标注阶段：⌘Z 撤销，⇧⌘Z 重做，数字 1–5 切换线条粗细，Delete 删除选中图形（未选中时撤销）。", body)
        add("• 完成：Enter 或 ⌘C 复制并关闭，⌘S 保存 PNG，⌘T 贴到屏幕，⌘W / Esc 取消。", body)
        add("• 文字：点击输入，Enter 确认、Esc 取消；选择工具双击文字可重新编辑。", body, gap: 8)
        add("工具与样式", head, gap: 3)
        add("• 工具栏：选择、矩形、圆角矩形、椭圆、箭头、双箭头、直线、折线、画笔、荧光笔、马赛克、模糊、文字、序号、放大镜、橡皮擦。", body)
        add("• 矩形 / 圆角矩形 / 椭圆 / 箭头 / 直线可再次点击工具按钮切换箭头样式与实线、虚线、点线。", body, gap: 8)
        add("长截屏与贴图", head, gap: 3)
        add("• 长截屏：点工具栏「长截屏」或菜单栏「长截屏」，框选后滚动页面自动拼接；拖上下蓝色手柄调高度；Enter 完成、Esc 取消。", body)
        add("• 贴图：F3 把剪贴板内容贴为悬浮图（图片直接贴，文字生成文字卡片）；⌘T 贴当前截图。", body)
        add("• 贴图操作：拖动移动，拖边缘或四角缩放，双击或 Esc 关闭；Option + 滚轮调透明度，⌘ + 滚轮缩放；右键可复制、另存为 PNG、旋转、翻转、灰度或关闭全部。", body, gap: 8)
        add("数据与隐私", head, gap: 3)
        add("• 截图历史：~/.剪影/history（可在「关于」页或菜单栏打开）；所有数据只保存在本机，不联网、不上传。", dim)
        tv.textStorage?.setAttributedString(s)
        if let lm = tv.layoutManager, let tc = tv.textContainer {
            lm.ensureLayout(for: tc)
            let used = lm.usedRect(for: tc)
            tv.frame = NSRect(x: 0, y: 0, width: 388, height: max(288, ceil(used.height) + 14))
        }
        scroll.documentView = tv
        v.addSubview(scroll)
        return v
    }

    private func buildAbout() -> NSView {
        let v = baseView()
        let version = (Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String) ?? "3.0"
        label(v, "剪影", y: 236, size: 24, bold: true)
        label(v, "版本 \(version) · 本地截图、标注与贴图工具", y: 204, color: .secondaryLabelColor)
        label(v, "界面与操作参照 Snipaste；长截屏为本应用附加功能。\n所有截图与历史记录只保存在本机，不联网、不上传。", y: 156, color: .secondaryLabelColor)
        label(v, "历史记录位置：~/.剪影/history", y: 100, color: .secondaryLabelColor)
        return v
    }

    // MARK: - 回调

    @objc private func toggle(_ sender: NSButton) {
        guard let key = sender.identifier?.rawValue else { return }
        Pref.set(key, sender.state == .on)
    }

    @objc private func sliderChanged(_ sender: NSSlider) {
        guard let key = sender.identifier?.rawValue else { return }
        Pref.set(key, Int(sender.doubleValue.rounded()))
    }
}
