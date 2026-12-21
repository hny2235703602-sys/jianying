import Cocoa

final class PinWindow: NSPanel {
    var image: NSImage
    init(image: NSImage) {
        self.image = image
        let vf = (NSScreen.main ?? NSScreen.screens[0]).visibleFrame
        let s = min(1, 0.9 * vf.width / max(image.size.width, 1), 0.9 * vf.height / max(image.size.height, 1))
        let size = NSSize(width: max(1, (image.size.width * s).rounded()), height: max(1, (image.size.height * s).rounded()))
        super.init(contentRect: NSRect(origin: .zero, size: size),
                   styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        isFloatingPanel = true
        level = .floating
        isOpaque = false
        backgroundColor = .clear
        hasShadow = Pref.flag("pinShadow")
        isReleasedWhenClosed = false
        hidesOnDeactivate = false
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        let v = PinView(frame: NSRect(origin: .zero, size: size), image: image)
        v.autoresizingMask = [.width, .height]
        contentView = v
        makeFirstResponder(v)
        setFrameOrigin(NSPoint(x: vf.midX - size.width / 2, y: vf.midY - size.height / 2))
    }
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }
}

final class PinView: NSView {
    var image: NSImage
    private var dragStart: NSPoint?
    private var originAtDrag: NSPoint = .zero

    private enum Edge {
        case none, left, right, top, bottom, topLeft, topRight, bottomLeft, bottomRight
        var hasLeft: Bool { self == .left || self == .topLeft || self == .bottomLeft }
        var hasRight: Bool { self == .right || self == .topRight || self == .bottomRight }
        var hasTop: Bool { self == .top || self == .topLeft || self == .topRight }
        var hasBottom: Bool { self == .bottom || self == .bottomLeft || self == .bottomRight }
    }
    private var resizeEdge: Edge = .none
    private var frameAtResize: NSRect = .zero
    private var mouseAtResize: NSPoint = .zero

    init(frame: NSRect, image: NSImage) {
        self.image = image
        super.init(frame: frame)
        wantsLayer = false
    }
    required init?(coder: NSCoder) { fatalError() }
    override var acceptsFirstResponder: Bool { true }

    override func draw(_ dirtyRect: NSRect) {
        image.draw(in: bounds)
        NSColor.white.withAlphaComponent(0.45).setStroke()
        let p = NSBezierPath(rect: bounds.insetBy(dx: 0.5, dy: 0.5))
        p.lineWidth = 1
        p.stroke()
    }

    private func hitEdge(_ p: NSPoint) -> Edge {
        let m: CGFloat = 7
        guard bounds.width > 12, bounds.height > 12 else { return .none }
        let l = p.x < m, r = p.x > bounds.width - m, b = p.y < m, t = p.y > bounds.height - m
        switch (l, r, t, b) {
        case (true, _, true, _): return .topLeft
        case (_, true, true, _): return .topRight
        case (true, _, _, true): return .bottomLeft
        case (_, true, _, true): return .bottomRight
        case (true, _, _, _): return .left
        case (_, true, _, _): return .right
        case (_, _, true, _): return .top
        case (_, _, _, true): return .bottom
        default: return .none
        }
    }

    override func mouseDown(with e: NSEvent) {
        window?.makeKey()
        window?.makeFirstResponder(self)
        if e.clickCount == 2 { window?.close(); return }
        let p = convert(e.locationInWindow, from: nil)
        let edge = hitEdge(p)
        if edge != .none {
            resizeEdge = edge
            frameAtResize = window?.frame ?? .zero
            mouseAtResize = NSEvent.mouseLocation
            dragStart = nil
            return
        }
        resizeEdge = .none
        dragStart = NSEvent.mouseLocation
        originAtDrag = window?.frame.origin ?? .zero
    }

    override func mouseDragged(with e: NSEvent) {
        guard let w = window else { return }
        let now = NSEvent.mouseLocation
        if resizeEdge != .none {
            let dx = now.x - mouseAtResize.x
            let dy = now.y - mouseAtResize.y
            var f = frameAtResize
            let minS: CGFloat = 24
            if resizeEdge.hasLeft {
                f.origin.x = min(f.origin.x + dx, frameAtResize.maxX - minS)
                f.size.width = frameAtResize.maxX - f.origin.x
            }
            if resizeEdge.hasRight {
                f.size.width = max(minS, frameAtResize.width + dx)
            }
            if resizeEdge.hasBottom {
                f.origin.y = min(f.origin.y + dy, frameAtResize.maxY - minS)
                f.size.height = frameAtResize.maxY - f.origin.y
            }
            if resizeEdge.hasTop {
                f.size.height = max(minS, frameAtResize.height + dy)
            }
            w.setFrame(f, display: true)
            frame = NSRect(origin: .zero, size: f.size)
            needsDisplay = true
            return
        }
        guard let s = dragStart else { return }
        w.setFrameOrigin(NSPoint(x: originAtDrag.x + now.x - s.x, y: originAtDrag.y + now.y - s.y))
    }

    override func mouseUp(with e: NSEvent) {
        dragStart = nil
        resizeEdge = .none
    }

    override func rightMouseDown(with e: NSEvent) {
        window?.makeKey()
        let menu = NSMenu()
        func item(_ t: String, _ a: Selector, _ key: String = "") {
            menu.addItem(withTitle: t, action: a, keyEquivalent: key).target = self
        }
        item("复制", #selector(copyImg), "c")
        item("另存为…", #selector(saveAs), "s")
        menu.addItem(.separator())
        item("顺时针旋转 90°", #selector(rotateCW))
        item("水平翻转", #selector(flipH))
        item("灰度", #selector(gray))
        menu.addItem(.separator())
        item("关闭", #selector(closePin))
        if PinManager.shared.count > 1 {
            item("关闭全部贴图", #selector(closeAllPins))
        }
        NSMenu.popUpContextMenu(menu, with: e, for: self)
    }

    override func scrollWheel(with e: NSEvent) {
        guard let w = window else { return }
        if e.modifierFlags.contains(.option) {
            alphaValue = min(1, max(0.15, alphaValue - e.scrollingDeltaY * 0.01))
            return
        }
        if e.modifierFlags.contains(.command) {
            let f = w.frame
            let s = e.scrollingDeltaY > 0 ? 1.08 : 0.92
            let next = NSRect(x: f.midX - f.width * s / 2, y: f.midY - f.height * s / 2, width: f.width * s, height: f.height * s)
            w.setFrame(next, display: true)
            frame = NSRect(origin: .zero, size: next.size)
            needsDisplay = true
        }
    }

    override func keyDown(with e: NSEvent) {
        if e.keyCode == 53 { window?.close(); return }
        if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers?.lowercased() == "c" { copyImg(); return }
        if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers?.lowercased() == "s" { saveAs(); return }
        super.keyDown(with: e)
    }

    @objc func rotateCW() { setImage(image.rotated90()) }
    @objc func flipH() { setImage(image.flippedHorizontal()) }
    @objc func gray() { setImage(image.grayscaleImage()) }
    @objc func copyImg() {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.writeObjects([image])
    }
    @objc func closePin() { window?.close() }
    @objc func closeAllPins() { PinManager.shared.closeAll() }

    @objc func saveAs() {
        let sp = NSSavePanel()
        sp.nameFieldStringValue = "剪影_贴图_\(timestampTag()).png"
        NSApp.activate(ignoringOtherApps: true)
        if sp.runModal() == .OK, let url = sp.url, let d = pngData(image) {
            try? d.write(to: url)
        }
    }

    private func setImage(_ img: NSImage) {
        image = img
        guard let w = window else { needsDisplay = true; return }
        let c = NSPoint(x: w.frame.midX, y: w.frame.midY)
        let vf = (w.screen ?? NSScreen.main ?? NSScreen.screens[0]).visibleFrame
        let s = min(1, 0.9 * vf.width / max(img.size.width, 1), 0.9 * vf.height / max(img.size.height, 1))
        let size = NSSize(width: max(1, (img.size.width * s).rounded()), height: max(1, (img.size.height * s).rounded()))
        w.setFrame(NSRect(x: c.x - size.width / 2, y: c.y - size.height / 2, width: size.width, height: size.height), display: true)
        frame = NSRect(origin: .zero, size: size)
        needsDisplay = true
    }
}

private extension NSImage {
    func rotated90() -> NSImage {
        let next = NSImage(size: NSSize(width: size.height, height: size.width))
        next.lockFocus()
        let t = NSAffineTransform()
        t.translateX(by: size.height, yBy: 0)
        t.rotate(byDegrees: 90)
        t.concat()
        draw(in: NSRect(origin: .zero, size: size))
        next.unlockFocus()
        return next
    }
    func flippedHorizontal() -> NSImage {
        let next = NSImage(size: size)
        next.lockFocus()
        let t = NSAffineTransform()
        t.translateX(by: size.width, yBy: 0)
        t.scaleX(by: -1, yBy: 1)
        t.concat()
        draw(in: NSRect(origin: .zero, size: size))
        next.unlockFocus()
        return next
    }
    func grayscaleImage() -> NSImage {
        guard let cg = self.cgImage(forProposedRect: nil, context: nil, hints: nil),
              let filter = CIFilter(name: "CIColorControls") else { return self }
        filter.setValue(CIImage(cgImage: cg), forKey: kCIInputImageKey)
        filter.setValue(0, forKey: kCIInputSaturationKey)
        guard let out = filter.outputImage,
              let rendered = CIContext().createCGImage(out, from: out.extent) else { return self }
        return NSImage(cgImage: rendered, size: size)
    }
}

final class PinManager: NSObject, NSWindowDelegate {
    static let shared = PinManager()
    private var windows: [PinWindow] = []
    var count: Int { windows.count }

    func pin(_ image: NSImage) {
        let w = PinWindow(image: image)
        w.delegate = self
        windows.append(w)
        w.orderFrontRegardless()
    }
    func pinLast() { if let img = AppActions.lastImage { pin(img) } }
    func showAll() { windows.forEach { $0.orderFrontRegardless() } }
    func hideAll() { windows.forEach { $0.orderOut(nil) } }
    func closeAll() { windows.forEach { $0.close() } }
    func windowWillClose(_ notification: Notification) {
        guard let w = notification.object as? PinWindow else { return }
        windows.removeAll { $0 === w }
    }
}
